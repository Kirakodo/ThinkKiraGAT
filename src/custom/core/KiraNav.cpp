// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA
#include "KiraNav.h"
#include "KiraLed.h"
#include "KiraMessages.h"
#include "KiraLive.h"
#include "KiraGps.h"
#include "FSCommon.h"
#include "KiraSettings.h"
#include "MeshService.h"
#include "NodeDB.h"
#include "RTC.h"
#include "SPILock.h"
#include "buzz.h"
#include "configuration.h"
#ifndef FILE_O_APPEND
#define FILE_O_APPEND "a"
#endif
#include "gps/GeoCoord.h"
#include "main.h"
#include "mesh/mesh-pb-constants.h"
#include <algorithm>
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace ThinkKira
{

KiraNav *kiraNav = nullptr;

// GPS schnell (alle 2 s, bleibt an): beim Navigieren, Aufzeichnen und kurz nachdem Navigation/Kompass/Karte angezeigt wurden
static uint32_t fastUntil = 0;
void gpsFastFor(uint32_t ms)
{
    fastUntil = millis() + ms;
}
bool gpsFast()
{
    if (kiraNav && (kiraNav->tracking() || (kiraNav->target().kind != TARGET_NONE && !kiraNav->paused())))
        return true;
    return fastUntil && (int32_t)(fastUntil - millis()) > 0;
}
// Nur Track läuft (kein Ziel, Navigation/Kompass/Karte nicht offen): GPS alle 10 s reicht, dazwischen Standby (Akku)
bool gpsTrackOnly()
{
    const bool shown = fastUntil && (int32_t)(fastUntil - millis()) > 0;
    return kiraNav && kiraNav->tracking() && !shown && (kiraNav->target().kind == TARGET_NONE || kiraNav->paused());
}

static const char *WP_PATH = "/kira/wp.txt";
static const char *TARGET_PATH = "/kira/target.txt";
static const char *TRACK_PATH = "/kira/track.txt"; // bis 0.8.2: ein Track; wird beim Start zu /kira/trk1.txt
static std::string trackPath(uint16_t id)
{
    return "/kira/trk" + std::to_string(id) + ".txt";
}
static const char *ROUTE_PATH = "/kira/route.txt";        // bis 0.7.8: eine Route, name|lat_i|lon_i je Zeile
static const char *ROUTES_PATH = "/kira/routes.txt";      // ab 0.7.9: #Name, dann Punkte
static const char *ROUTE_POS_PATH = "/kira/routepos.txt"; // Index des angesteuerten Punkts, leer = keine Route

bool imperialUnits()
{
    return config.display.units == meshtastic_Config_DisplayConfig_DisplayUnits_IMPERIAL;
}

std::string formatSpeed(float kmh)
{
    char b[16];
    if (imperialUnits())
        snprintf(b, sizeof(b), "%.1f mph", kmh / 1.609344f);
    else {
        snprintf(b, sizeof(b), "%.1f km/h", kmh);
        if (char *dot = strchr(b, '.'))
            *dot = ',';
    }
    return b;
}

std::string formatAltitude(float m)
{
    char b[16];
    snprintf(b, sizeof(b), imperialUnits() ? "%d ft" : "%d m", (int)lroundf(imperialUnits() ? m * 3.28084f : m));
    return b;
}

std::string formatClock(int h, int m, bool suffix)
{
    char b[16];
    if (config.display.use_12h_clock) {
        int hh = h % 12 ? h % 12 : 12;
        snprintf(b, sizeof(b), suffix ? "%d:%02d %s" : "%d:%02d", hh, m, h < 12 ? "AM" : "PM");
    } else
        snprintf(b, sizeof(b), "%02d:%02d", h, m);
    return b;
}

std::string formatDistance(float m)
{
    char b[16];
    if (imperialUnits()) {
        const float mi = m / 1609.344f;
        if (mi < 0.1f)
            snprintf(b, sizeof(b), "%u ft", (unsigned)(m * 3.28084f + 0.5f));
        else if (mi < 10)
            snprintf(b, sizeof(b), "%.1f mi", mi);
        else
            snprintf(b, sizeof(b), "%u mi", (unsigned)(mi + 0.5f));
        return b;
    }
    if (m < 1000)
        snprintf(b, sizeof(b), "%u m", (unsigned)(m + 0.5f));
    else if (m < 10000) {
        snprintf(b, sizeof(b), "%.1f km", m / 1000);
        if (char *dot = strchr(b, '.'))
            *dot = ','; // deutsch: Komma
    } else
        snprintf(b, sizeof(b), "%u km", (unsigned)(m / 1000 + 0.5f));
    return b;
}

static float toDeg(float rad)
{
    float d = rad * 180.0f / (float)M_PI;
    return d < 0 ? d + 360 : d;
}

// Liest eine ganze Datei (klein) als Text
static std::string readFile(const char *path, size_t max)
{
    std::string t;
#ifdef FSCom
    concurrency::LockGuard g(spiLock);
    File f = FSCom.open(path, FILE_O_READ);
    if (f) {
        while (f.available() && t.size() < max)
            t += (char)f.read();
        f.close();
    }
#endif
    return t;
}

static bool writeFile(const char *path, const std::string &text, bool append = false)
{
#ifdef FSCom
    concurrency::LockGuard g(spiLock);
    FSCom.mkdir("/kira");
    File f = FSCom.open(path, append ? FILE_O_APPEND : FILE_O_WRITE);
    if (!f)
        return false;
    f.print(text.c_str());
    f.close();
    return true;
#else
    return false;
#endif
}

KiraNav::KiraNav() : OSThread("KiraNav")
{
    kiraNav = this;
    arrivalRadius = settings().arrive;
#ifdef BUTTON_PIN_ALT
    // Abgesicherter Start: Zweittaste beim Einschalten halten → gespeichertes Ziel, Route und Track werden gelöscht,
    // falls eine kaputte Datei den Start verhindert
    pinMode(BUTTON_PIN_ALT, INPUT_PULLUP);
    delay(2);
    if (digitalRead(BUTTON_PIN_ALT) == LOW) {
        LOG_WARN("[Kira] Abgesicherter Start: Navigationsdaten werden verworfen");
        concurrency::LockGuard g(spiLock);
        FSCom.remove(TARGET_PATH);
        FSCom.remove(ROUTE_POS_PATH);
        FSCom.remove(ROUTE_PATH);
        FSCom.remove(ROUTES_PATH);
        FSCom.remove(TRACK_PATH);
        for (uint16_t id = 0; id < 300; id++)
            FSCom.remove(trackPath(id).c_str());
        safeStart = true;
    }
#endif
    loadTarget();
    loadRoute();
    loadTracks();
    setIntervalFromNow(5000);
}

// ---------------------------------------------------------------- Wegpunkte

void KiraNav::loadWaypoints()
{
    wpLoaded = true;
    wps.clear();
    std::string t = readFile(WP_PATH, 8000);
    size_t pos = 0;
    while (pos < t.size() && wps.size() < WP_MAX) {
        size_t nl = t.find('\n', pos);
        if (nl == std::string::npos)
            nl = t.size();
        std::string line = t.substr(pos, nl - pos);
        pos = nl + 1;
        size_t a = line.find('|'), b = line.find('|', a + 1), c = line.find('|', b + 1);
        if (a == std::string::npos || b == std::string::npos)
            continue;
        Waypoint w;
        strncpy(w.name, line.substr(0, a).c_str(), sizeof(w.name) - 1);
        w.lat = strtol(line.c_str() + a + 1, nullptr, 10);
        w.lon = strtol(line.c_str() + b + 1, nullptr, 10);
        w.time = c == std::string::npos ? 0 : strtoul(line.c_str() + c + 1, nullptr, 10);
        wps.push_back(w);
    }
}

bool KiraNav::saveWaypoints()
{
    std::string t;
    char b[80];
    for (const Waypoint &w : wps) {
        snprintf(b, sizeof(b), "%s|%ld|%ld|%lu\n", w.name, (long)w.lat, (long)w.lon, (unsigned long)w.time);
        t += b;
    }
    rev++;
    return writeFile(WP_PATH, t);
}

const std::vector<Waypoint> &KiraNav::waypoints()
{
    if (!wpLoaded)
        loadWaypoints();
    return wps;
}

bool KiraNav::addWaypoint(const char *name, int32_t lat, int32_t lon, uint32_t time)
{
    waypoints();
    if (!lat && !lon)
        return false;
    // gleicher Name + fast gleicher Ort (z. B. erneut empfangen) → ersetzen statt doppelt
    for (Waypoint &w : wps)
        if (!strcmp(w.name, name) && abs(w.lat - lat) < 100 && abs(w.lon - lon) < 100) {
            w.lat = lat;
            w.lon = lon;
            return saveWaypoints();
        }
    if (wps.size() >= WP_MAX)
        return false;
    Waypoint w;
    strncpy(w.name, name, sizeof(w.name) - 1);
    for (char *c = w.name; *c; c++)
        if (*c == '|' || *c == '\n')
            *c = ' ';
    w.lat = lat;
    w.lon = lon;
    w.time = time;
    wps.push_back(w);
    return saveWaypoints();
}

bool KiraNav::addHere(std::string &nameOut)
{
    if (!localPosition.latitude_i && !localPosition.longitude_i)
        return false;
    waypoints();
    // nächster freier Name WP01, WP02, …
    char n[20];
    for (int i = 1; i < 100; i++) {
        snprintf(n, sizeof(n), "WP%02d", i);
        bool used = false;
        for (const Waypoint &w : wps)
            used |= !strcmp(w.name, n);
        if (!used)
            break;
    }
    nameOut = n;
    return addWaypoint(n, localPosition.latitude_i, localPosition.longitude_i, getValidTime(RTCQualityDevice));
}

bool KiraNav::removeWaypoint(size_t i)
{
    waypoints();
    if (i >= wps.size())
        return false;
    wps.erase(wps.begin() + i);
    return saveWaypoints();
}

bool KiraNav::clearWaypoints()
{
    waypoints();
    wps.clear();
    return saveWaypoints();
}

bool KiraNav::renameWaypoint(size_t i, const char *name)
{
    waypoints();
    if (i >= wps.size() || !*name)
        return false;
    memset(wps[i].name, 0, sizeof(wps[i].name));
    strncpy(wps[i].name, name, sizeof(wps[i].name) - 1);
    for (char *c = wps[i].name; *c; c++)
        if (*c == '|' || *c == '\n')
            *c = ' ';
    return saveWaypoints();
}

bool KiraNav::sendWaypointToMesh(size_t i)
{
    waypoints();
    if (i >= wps.size() || !router)
        return false;
    meshtastic_Waypoint w = meshtastic_Waypoint_init_zero;
    w.id = (uint32_t)random(1, 0x7fffffff);
    w.has_latitude_i = w.has_longitude_i = true;
    w.latitude_i = wps[i].lat;
    w.longitude_i = wps[i].lon;
    strncpy(w.name, wps[i].name, sizeof(w.name) - 1);
    meshtastic_MeshPacket *p = router->allocForSending();
    if (!p)
        return false;
    p->to = NODENUM_BROADCAST;
    p->decoded.portnum = meshtastic_PortNum_WAYPOINT_APP;
    p->decoded.payload.size =
        pb_encode_to_bytes(p->decoded.payload.bytes, sizeof(p->decoded.payload.bytes), &meshtastic_Waypoint_msg, &w);
    service->sendToMesh(p, RX_SRC_LOCAL, true);
    return true;
}

std::vector<size_t> KiraNav::waypointsByDistance()
{
    waypoints();
    std::vector<size_t> idx(wps.size());
    for (size_t i = 0; i < idx.size(); i++)
        idx[i] = i;
    if (nav.havePos) {
        double la = localPosition.latitude_i * 1e-7, lo = localPosition.longitude_i * 1e-7;
        std::vector<float> d(wps.size());
        for (size_t i = 0; i < wps.size(); i++)
            d[i] = GeoCoord::latLongToMeter(la, lo, wps[i].lat * 1e-7, wps[i].lon * 1e-7);
        std::sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return d[a] < d[b]; });
    }
    return idx;
}

// ---------------------------------------------------------------- Ziel

void KiraNav::loadTarget()
{
    std::string t = readFile(TARGET_PATH, 200);
    if (t.empty())
        return;
    // art|name|lat|lon|knoten
    char buf[200];
    strncpy(buf, t.c_str(), sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    char *f[5] = {nullptr};
    char *p = buf;
    for (int i = 0; i < 5 && p; i++) {
        f[i] = p;
        p = strchr(p, '|');
        if (p)
            *p++ = 0;
    }
    if (!f[4])
        return;
    tgt.kind = (TargetKind)atoi(f[0]);
    strncpy(tgt.name, f[1], sizeof(tgt.name) - 1);
    tgt.lat = strtol(f[2], nullptr, 10);
    tgt.lon = strtol(f[3], nullptr, 10);
    tgt.node = strtoul(f[4], nullptr, 10);
}

void KiraNav::saveTarget()
{
    char b[120];
    snprintf(b, sizeof(b), "%u|%s|%ld|%ld|%lu\n", (unsigned)tgt.kind, tgt.name, (long)tgt.lat, (long)tgt.lon, (unsigned long)tgt.node);
    writeFile(TARGET_PATH, tgt.kind == TARGET_NONE ? std::string() : std::string(b));
}

void KiraNav::setTarget(const Target &t)
{
    if (rteIdx >= 0) { // anderes Ziel gewählt: Route endet
        rteIdx = rteNo = -1;
        saveRoutePos();
    }
    tgt = t;
    pauseOn = false;
    saveTarget();
    rev++;
    setIntervalFromNow(0); // sofort neu berechnen
}

void KiraNav::clearTarget()
{
    if (rteIdx >= 0) {
        rteIdx = rteNo = -1;
        saveRoutePos();
    }
    tgt = Target();
    pauseOn = false;
    nav.haveTarget = false;
    saveTarget();
    rev++;
}

void KiraNav::onArrived()
{
    LOG_INFO("[Kira] Ziel erreicht: %s", tgt.name);
    playComboTune();
    ledEvent(LED_ARRIVE);
    // Route: weiter zum nächsten Punkt
    if (rteIdx >= 0 && rteIdx + 1 < (int)rte.size()) {
        rteIdx++;
        saveRoutePos();
        aimRoute();
        legFlag = true;
        return;
    }
    arrivedFlag = true;
    clearTarget();
}

// ---------------------------------------------------------------- Route

// Datei /kira/routes.txt: je Route eine Zeile „#Name“, danach Punkte „name|lat_i|lon_i“
static void parseRoutes(const std::string &t, std::vector<Route> &out)
{
    out.clear();
    size_t pos = 0;
    while (pos < t.size()) {
        size_t nl = t.find('\n', pos);
        if (nl == std::string::npos)
            nl = t.size();
        std::string line = t.substr(pos, nl - pos);
        pos = nl + 1;
        if (!line.empty() && line[0] == '#') {
            if (out.size() >= ROUTES_MAX)
                break;
            out.emplace_back();
            strncpy(out.back().name, line.c_str() + 1, sizeof(out.back().name) - 1);
            continue;
        }
        size_t a = line.find('|'), b = line.find('|', a + 1);
        if (a == std::string::npos || b == std::string::npos)
            continue;
        if (out.empty()) { // alte Datei ohne Namen
            out.emplace_back();
            strncpy(out.back().name, "Route", sizeof(out.back().name) - 1);
        }
        if (out.back().pts.size() >= ROUTE_MAX)
            continue;
        Waypoint w;
        strncpy(w.name, line.substr(0, a).c_str(), sizeof(w.name) - 1);
        w.lat = strtol(line.c_str() + a + 1, nullptr, 10);
        w.lon = strtol(line.c_str() + b + 1, nullptr, 10);
        if (w.lat || w.lon)
            out.back().pts.push_back(w);
    }
}

static void cleanName(char *n)
{
    for (char *c = n; *c; c++)
        if (*c == '|' || *c == '\n' || *c == '\r' || (c == n && *c == '#'))
            *c = ' ';
}

void KiraNav::loadRoute()
{
    rteLoaded = true;
    std::string t = readFile(ROUTES_PATH, 20000);
    if (t.empty())
        t = readFile(ROUTE_PATH, 3000); // bis 0.7.8: eine Route ohne Namen
    parseRoutes(t, rtes);
    // routepos: „route|punkt“ (alt: nur „punkt“)
    std::string p = readFile(ROUTE_POS_PATH, 16);
    rteNo = -1;
    rteIdx = -1;
    if (!p.empty()) {
        size_t bar = p.find('|');
        rteNo = bar == std::string::npos ? 0 : (int16_t)atoi(p.c_str());
        rteIdx = (int16_t)atoi(bar == std::string::npos ? p.c_str() : p.c_str() + bar + 1);
    }
    if (rteNo < 0 || rteNo >= (int)rtes.size() || rteIdx < 0 || rteIdx >= (int)rtes[rteNo].pts.size()) {
        rteNo = rteIdx = -1;
        rte.clear();
    } else
        rte = rtes[rteNo].pts;
}

const std::vector<Route> &KiraNav::routes()
{
    if (!rteLoaded)
        loadRoute();
    return rtes;
}

bool KiraNav::saveRoutes()
{
    std::string t;
    char b[64];
    for (const Route &r : rtes) {
        t += "#";
        t += r.name;
        t += "\n";
        for (const Waypoint &w : r.pts) {
            snprintf(b, sizeof(b), "%s|%ld|%ld\n", w.name, (long)w.lat, (long)w.lon);
            t += b;
        }
    }
    rev++;
    bool ok = writeFile(ROUTES_PATH, t);
#ifdef FSCom
    if (ok) {
        concurrency::LockGuard g(spiLock);
        FSCom.remove(ROUTE_PATH); // alte Einzel-Route ist übernommen
    }
#endif
    return ok;
}

void KiraNav::routeBegin(const char *name)
{
    rteBuf = Route();
    strncpy(rteBuf.name, name && *name ? name : "Route", sizeof(rteBuf.name) - 1);
    cleanName(rteBuf.name);
}

bool KiraNav::routeAdd(const char *name, int32_t lat, int32_t lon)
{
    if (rteBuf.pts.size() >= ROUTE_MAX || (!lat && !lon))
        return false;
    Waypoint w;
    strncpy(w.name, name, sizeof(w.name) - 1);
    cleanName(w.name);
    w.lat = lat;
    w.lon = lon;
    rteBuf.pts.push_back(w);
    return true;
}

void KiraNav::stopRouteIf(int no)
{
    if (rteNo >= 0 && (no < 0 || no == rteNo)) { // laufende Route geändert/gelöscht: Navigation beenden
        rteNo = rteIdx = -1;
        rte.clear();
        saveRoutePos();
        tgt = Target();
        nav.haveTarget = false;
        saveTarget();
    }
}

int KiraNav::routeCommit()
{
    routes();
    int no = -1;
    for (size_t i = 0; i < rtes.size(); i++)
        if (!strcmp(rtes[i].name, rteBuf.name))
            no = (int)i;
    if (no < 0) {
        if (rtes.size() >= ROUTES_MAX)
            return -1;
        rtes.push_back(rteBuf);
        no = (int)rtes.size() - 1;
    } else {
        stopRouteIf(no);
        rtes[no] = rteBuf;
    }
    rteBuf = Route();
    return saveRoutes() ? (int)rtes[no].pts.size() : -1;
}

bool KiraNav::routeDelete(const char *name)
{
    routes();
    if (!name || !*name) {
        stopRouteIf(-1);
        rtes.clear();
        return saveRoutes();
    }
    for (size_t i = 0; i < rtes.size(); i++)
        if (!strcmp(rtes[i].name, name)) {
            stopRouteIf((int)i);
            if (rteNo > (int)i) {
                rteNo--;
                saveRoutePos();
            }
            rtes.erase(rtes.begin() + i);
            return saveRoutes();
        }
    return false;
}

bool KiraNav::startRoute(size_t no, size_t from)
{
    routes();
    if (no >= rtes.size() || from >= rtes[no].pts.size())
        return false;
    rteNo = (int16_t)no;
    rte = rtes[no].pts;
    rteIdx = (int16_t)from;
    pauseOn = false;
    saveRoutePos();
    aimRoute();
    return true;
}

void KiraNav::aimRoute()
{
    const Waypoint &w = rte[rteIdx];
    Target t;
    t.kind = TARGET_POINT;
    snprintf(t.name, sizeof(t.name), "%d/%d %s", rteIdx + 1, (int)rte.size(), w.name);
    t.lat = w.lat;
    t.lon = w.lon;
    tgt = t; // nicht setTarget(): das würde die Route beenden
    saveTarget();
    rev++;
    setIntervalFromNow(0);
}

void KiraNav::saveRoutePos()
{
    char b[16];
    snprintf(b, sizeof(b), "%d|%d", rteNo, rteIdx);
    writeFile(ROUTE_POS_PATH, rteIdx >= 0 && rteNo >= 0 ? std::string(b) : std::string());
}

// ---------------------------------------------------------------- Track

// Tracks suchen: /kira/trk<id>.txt (alte /kira/track.txt wird Track 1), Punkte zählen, Startzeit aus der ersten Zeile
void KiraNav::loadTracks()
{
    trks.clear();
#ifdef FSCom
    {
        concurrency::LockGuard g(spiLock);
        if (FSCom.exists(TRACK_PATH) && !FSCom.exists(trackPath(1).c_str()))
            FSCom.rename(TRACK_PATH, trackPath(1).c_str());
        File dir = FSCom.open("/kira", FILE_O_READ);
        if (dir) {
            for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
                const char *n = strrchr(f.name(), '/');
                n = n ? n + 1 : f.name();
                if (!strncmp(n, "trk", 3) && strstr(n, ".txt") && isdigit((unsigned char)n[3]))
                    trks.push_back({(uint16_t)atoi(n + 3), 0, 0});
                f.close();
            }
            dir.close();
        }
    }
#endif
    std::sort(trks.begin(), trks.end(), [](const TrackInfo &a, const TrackInfo &b) { return a.id < b.id; });
    // Startzeit der Datei (UTC) in Ortszeit umrechnen: Abstand wie jetzt
    int32_t tzOff = (int32_t)getValidTime(RTCQualityDevice, true) - (int32_t)getValidTime(RTCQualityDevice);
    for (TrackInfo &t : trks) {
        for (size_t off = 0; off < 4u * 1024 * 1024; off += 512) { // Punkte zählen, ohne die ganze Datei zu laden
            std::string c = trackChunk(off, 512, t.id);
            if (c.empty())
                break;
            if (!off) {
                size_t c2 = c.find(',', c.find(',') + 1), nl = c.find('\n');
                uint32_t utc = c2 < nl ? strtoul(c.c_str() + c2 + 1, nullptr, 10) : 0;
                t.start = utc ? utc + tzOff : 0;
            }
            t.points += std::count(c.begin(), c.end(), '\n');
        }
    }
    while (trks.size() > MAX_TRACKS)
        deleteTrack(trks.front().id);
}

int KiraNav::latestTrack() const
{
    if (trackOn)
        return trackId;
    return trks.empty() ? -1 : trks.back().id;
}

uint32_t KiraNav::trackPoints() const
{
    int id = latestTrack();
    for (const TrackInfo &t : trks)
        if (t.id == id)
            return t.points;
    return 0;
}

void KiraNav::setTracking(bool on)
{
    if (on && !trackOn) { // immer ein neuer Track; der älteste fällt weg, wenn schon MAX_TRACKS da sind
        while (trks.size() >= MAX_TRACKS)
            deleteTrack(trks.front().id);
        trackId = trks.empty() ? 1 : trks.back().id + 1;
        trks.push_back({trackId, getValidTime(RTCQualityDevice, true), 0});
        trackLat = trackLon = 0;
    } else if (!on && trackOn) {
        trackOn = false;
        int id = trackId;
        auto it = std::find_if(trks.begin(), trks.end(), [id](const TrackInfo &t) { return t.id == id; });
        if (it != trks.end() && it->points == 0) // leer: nicht behalten
            deleteTrack(id);
    }
    trackOn = on;
    trackMs = 0;
    rev++;
}

bool KiraNav::deleteTrack(uint16_t id)
{
    if (trackOn && trackId == id)
        trackOn = false;
#ifdef FSCom
    {
        concurrency::LockGuard g(spiLock);
        FSCom.remove(trackPath(id).c_str());
    }
#endif
    trks.erase(std::remove_if(trks.begin(), trks.end(), [id](const TrackInfo &t) { return t.id == id; }), trks.end());
    rev++;
    return true;
}

bool KiraNav::clearTrack()
{
    while (!trks.empty())
        deleteTrack(trks.front().id);
    trackOn = false;
    rev++;
    return true;
}

std::string KiraNav::trackChunk(size_t offset, size_t len, int id)
{
    // Nur innerhalb der Dateigröße lesen: hinter dem Ende meldet available() einen negativen Wert (= „wahr“) und
    // read() liefert -1. Das ergab früher endlos Datenmüll (Track-Abruf hing, Gerät startete nicht mehr).
    std::string t;
    if (id < 0)
        id = latestTrack();
    if (id < 0)
        return t;
#ifdef FSCom
    concurrency::LockGuard g(spiLock);
    File f = FSCom.open(trackPath(id).c_str(), FILE_O_READ);
    if (f) {
        size_t size = f.size();
        if (offset < size && f.seek(offset)) {
            size_t n = std::min(len, size - offset);
            t.resize(n);
            int got = f.read((uint8_t *)&t[0], n);
            t.resize(got > 0 ? (size_t)got : 0);
        }
        f.close();
    }
#endif
    return t;
}

// ---------------------------------------------------------------- laufend (1 s)

int32_t KiraNav::runOnce()
{
    uint32_t now = millis();
    nav.havePos = localPosition.latitude_i || localPosition.longitude_i;
    if (nav.havePos) {
        double la = localPosition.latitude_i * 1e-7, lo = localPosition.longitude_i * 1e-7;
        // Tempo und Richtung aus der zurückgelegten Strecke seit einem Ankerpunkt: erst ab 8 m (GPS-Zittern im Stand
        // liegt bei ein paar Metern) bzw. nach 15 s. GPS-Tempo/-Kurs werden nicht genutzt (Einheit im GPS-Code uneinheitlich,
        // beim Gehen zu unruhig).
        float speed = -1;
        if (!lastFixMs) {
            lastLat = localPosition.latitude_i;
            lastLon = localPosition.longitude_i;
            lastFixMs = now;
        } else {
            float moved = GeoCoord::latLongToMeter(lastLat * 1e-7, lastLon * 1e-7, la, lo);
            float dt = (now - lastFixMs) / 1000.0f;
            if ((moved >= 8 && dt >= 1) || dt >= 15) {
                speed = moved / dt * 3.6f;
                if (moved >= 8)
                    nav.course = toDeg(GeoCoord::bearing(lastLat * 1e-7, lastLon * 1e-7, la, lo));
                lastLat = localPosition.latitude_i;
                lastLon = localPosition.longitude_i;
                lastFixMs = now;
            }
        }
        if (speed >= 0)
            nav.speedKmh = nav.speedKmh * 0.4f + speed * 0.6f;
        nav.moving = nav.speedKmh >= MIN_SPEED_KMH;

        // Ziel
        // Geräte-Ziel (Knoten oder Live): jeweils die neueste Position nehmen – Live-Seite (WLAN), Funk-Position oder
        // SOS-Text (Funk). Fällt WLAN weg, übernimmt so automatisch der Funk und umgekehrt.
        nav.src = 0;
        nav.srcAge = 0;
        if (tgt.kind == TARGET_NODE || tgt.kind == TARGET_LIVE) {
            uint32_t nowT = getValidTime(RTCQualityDevice, true), best = 0;
            auto take = [&](int32_t la2, int32_t lo2, uint32_t t, uint8_t src) {
                if ((!la2 && !lo2) || (nav.src && t <= best))
                    return;
                best = t;
                tgt.lat = la2;
                tgt.lon = lo2;
                nav.src = src;
            };
            LiveDev ld;
            if (liveDevGet(tgt.node, ld))
                take(ld.lat, ld.lon, ld.recv, 1);
            meshtastic_PositionLite p;
            if (nodeDB->copyNodePosition(tgt.node, p)) {
                meshtastic_NodeInfoLite *ni = nodeDB->getMeshNode(tgt.node);
                take(p.latitude_i, p.longitude_i, p.time ? p.time : (ni ? ni->last_heard : 0), 2);
            }
            const KiraMessageModule::Sos *so = kiraMessages ? &kiraMessages->sos() : nullptr;
            if (so && so->from == tgt.node && (so->lat || so->lon) && nowT)
                take(so->lat, so->lon, nowT - (millis() - so->atMs) / 1000 + 1, 2); // +1: bei Gleichstand den genauen SOS-Text
            if (best && nowT >= best)
                nav.srcAge = nowT - best;
        }
        liveFollow((tgt.kind == TARGET_LIVE || tgt.kind == TARGET_NODE) && !pauseOn ? tgt.node : 0);
        nav.haveTarget = tgt.kind != TARGET_NONE && (tgt.lat || tgt.lon);
        if (nav.haveTarget) {
            nav.distance = GeoCoord::latLongToMeter(la, lo, tgt.lat * 1e-7, tgt.lon * 1e-7);
            nav.bearing = toDeg(GeoCoord::bearing(la, lo, tgt.lat * 1e-7, tgt.lon * 1e-7));
            nav.etaSec = nav.speedKmh >= MIN_SPEED_KMH ? (uint32_t)(nav.distance / (nav.speedKmh / 3.6f)) : 0;
            if (nav.distance <= arrivalRadius && !pauseOn)
                onArrived();
        }

        // Track: alle 10 s, wenn mindestens 10 m weiter
        if (trackOn && now - trackMs >= 10000) {
            float d = trackLat || trackLon ? GeoCoord::latLongToMeter(trackLat * 1e-7, trackLon * 1e-7, la, lo) : 1e9f;
            if (d >= 10) {
                char b[48];
                snprintf(b, sizeof(b), "%ld,%ld,%lu\n", (long)localPosition.latitude_i, (long)localPosition.longitude_i,
                         (unsigned long)getValidTime(RTCQualityDevice));
                if (writeFile(trackPath(trackId).c_str(), b, true)) {
                    for (TrackInfo &t : trks)
                        if (t.id == trackId)
                            t.points++;
                    trackLat = localPosition.latitude_i;
                    trackLon = localPosition.longitude_i;
                }
            }
            trackMs = now;
        }
    } else
        nav.haveTarget = tgt.kind != TARGET_NONE;
    return 1000;
}

// ---------------------------------------------------------------- Empfang von Meshtastic-Wegpunkten

KiraWaypointRx::KiraWaypointRx() : SinglePortModule("kirawp", meshtastic_PortNum_WAYPOINT_APP) {}

ProcessMessage KiraWaypointRx::handleReceived(const meshtastic_MeshPacket &mp)
{
    meshtastic_Waypoint w = meshtastic_Waypoint_init_zero;
    if (kiraNav && pb_decode_from_bytes(mp.decoded.payload.bytes, mp.decoded.payload.size, &meshtastic_Waypoint_msg, &w) &&
        w.has_latitude_i && w.has_longitude_i && (w.expire == 0 || w.expire > getValidTime(RTCQualityDevice))) {
        char name[20];
        strncpy(name, w.name[0] ? w.name : "Wegpunkt", sizeof(name) - 1);
        name[sizeof(name) - 1] = 0;
        kiraNav->addWaypoint(name, w.latitude_i, w.longitude_i, mp.rx_time);
        LOG_INFO("[Kira] Wegpunkt empfangen: %s", name);
    }
    return ProcessMessage::CONTINUE; // Meshtastic-Wegpunktmodul bekommt ihn auch
}

} // namespace ThinkKira
#endif
