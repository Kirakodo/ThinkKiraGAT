// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && !HAS_SCREEN
#include "KiraNav.h"
#include "FSCommon.h"
#include "SPILock.h"
#include "KiraTrack.h"
#include "KiraPower.h"
#include "KiraSettings.h"
#include "NodeDB.h"
#include "RTC.h"
#include "WaypointStore.h"
#include "concurrency/OSThread.h"
#include "gps/GeoCoord.h"
#include "mesh-pb-constants.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

namespace ThinkKira
{

static constexpr float MIN_SPEED_KMH = 1.5f;
static constexpr const char *ROUTES_PATH = "/kira/routes.txt";
static constexpr uint32_t GPS_FAST_MS = 2000;

static float toDeg(float r)
{
    float d = r * 180.0f / (float)M_PI;
    while (d < 0)
        d += 360;
    while (d >= 360)
        d -= 360;
    return d;
}

class Nav : private concurrency::OSThread
{
  public:
    Nav() : OSThread("KiraNav") {}
    NavInfo nav;
    Target tgt;
    bool arrived = false, legFlag = false;
    uint32_t fastUntil = 0;
    // Routen
    bool rtesLoaded = false;
    std::vector<Route> rtes;
    Route rteBuf;
    int rteNo = -1, rteIdx = -1;
    // Track
    bool trackOn = false;
    int trackId = -1;
    int32_t trackLat = 0, trackLon = 0;
    uint32_t trackMs = 0;

    void aimRoute()
    {
        const RoutePoint &w = rtes[rteNo].pts[rteIdx];
        Target t;
        t.kind = TARGET_WAYPOINT;
        snprintf(t.name, sizeof(t.name), "%d/%d %s", rteIdx + 1, (int)rtes[rteNo].pts.size(), w.name);
        t.lat = w.lat;
        t.lon = w.lon;
        tgt = t;
        fastUntil = millis() + 60000;
    }

  private:
    int32_t lastLat = 0, lastLon = 0;
    uint32_t lastFixMs = 0;

    int32_t runOnce() override
    {
        uint32_t now = millis();
        nav.havePos = localPosition.latitude_i || localPosition.longitude_i;
        if (!nav.havePos) {
            nav.haveTarget = false;
            return 1000;
        }
        double la = localPosition.latitude_i * 1e-7, lo = localPosition.longitude_i * 1e-7;
        // Tempo und Kurs aus der Strecke seit einem Ankerpunkt (erst ab 8 m, sonst stört das GPS-Zittern im Stand)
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

        if (tgt.kind == TARGET_NODE) { // Knoten: immer die neueste gemeldete Position
            meshtastic_PositionLite p;
            if (nodeDB->copyNodePosition(tgt.id, p) && (p.latitude_i || p.longitude_i)) {
                tgt.lat = p.latitude_i;
                tgt.lon = p.longitude_i;
            }
        }
        nav.haveTarget = tgt.kind != TARGET_NONE && (tgt.lat || tgt.lon);
        if (nav.haveTarget) {
            double tla = tgt.lat * 1e-7, tlo = tgt.lon * 1e-7;
            nav.distance = GeoCoord::latLongToMeter(la, lo, tla, tlo);
            nav.bearing = toDeg(GeoCoord::bearing(la, lo, tla, tlo));
            nav.etaSec = nav.moving ? (uint32_t)(nav.distance / (nav.speedKmh / 3.6f)) : 0;
            if (tgt.kind == TARGET_WAYPOINT && nav.distance <= settings().arrive) {
                if (rteNo >= 0 && rteNo < (int)rtes.size() && rteIdx + 1 < (int)rtes[rteNo].pts.size()) {
                    rteIdx++; // Route: weiter zum nächsten Punkt
                    aimRoute();
                    legFlag = true;
                } else {
                    arrived = true;
                    rteNo = rteIdx = -1;
                    tgt = Target();
                    nav.haveTarget = false;
                }
            }
        }
        // Track: alle 10 s, wenn mindestens 10 m weiter
        if (trackOn && now - trackMs >= 10000) {
            float d = trackLat || trackLon ? GeoCoord::latLongToMeter(trackLat * 1e-7, trackLon * 1e-7, la, lo) : 1e9f;
            if (d >= 10) {
                if (trackAppend((uint16_t)trackId, localPosition.latitude_i, localPosition.longitude_i,
                                getValidTime(RTCQualityDevice))) {
                    trackLat = localPosition.latitude_i;
                    trackLon = localPosition.longitude_i;
                } else
                    trackOn = false; // Platz voll
            }
            trackMs = now;
        }
        return 1000;
    }
};

static Nav *nav = nullptr;
static const NavInfo emptyInfo;
static const Target emptyTarget;

void navBegin()
{
    if (!nav)
        nav = new Nav();
}
const NavInfo &navInfo()
{
    return nav ? nav->nav : emptyInfo;
}
const Target &navTarget()
{
    return nav ? nav->tgt : emptyTarget;
}
void navSetWaypoint(uint32_t id)
{
    const StoredWaypoint *w = waypointStore.findWaypoint(id);
    if (!nav || !w)
        return;
    Target t;
    t.kind = TARGET_WAYPOINT;
    t.id = id;
    t.lat = w->waypoint.latitude_i;
    t.lon = w->waypoint.longitude_i;
    strncpy(t.name, w->waypoint.name, sizeof(t.name) - 1);
    nav->tgt = t;
    nav->rteNo = nav->rteIdx = -1;
    nav->fastUntil = millis() + 60000;
}
void navSetNode(uint32_t num)
{
    meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(num);
    if (!nav || !n)
        return;
    Target t;
    t.kind = TARGET_NODE;
    t.id = num;
    meshtastic_PositionLite p;
    if (nodeDB->copyNodePosition(num, p)) {
        t.lat = p.latitude_i;
        t.lon = p.longitude_i;
    }
    strncpy(t.name, n->long_name[0] ? n->long_name : n->short_name, sizeof(t.name) - 1);
    nav->tgt = t;
    nav->rteNo = nav->rteIdx = -1;
    nav->fastUntil = millis() + 60000;
}
void navSetPoint(const char *name, int32_t lat, int32_t lon)
{
    if (!nav || (!lat && !lon))
        return;
    Target t;
    t.kind = TARGET_WAYPOINT;
    t.id = 0;
    t.lat = lat;
    t.lon = lon;
    strncpy(t.name, name, sizeof(t.name) - 1);
    nav->tgt = t;
    nav->rteNo = nav->rteIdx = -1;
    nav->fastUntil = millis() + 60000;
}
void navClear()
{
    if (nav) {
        nav->tgt = Target();
        nav->rteNo = nav->rteIdx = -1;
    }
}
bool navArrived()
{
    if (!nav || !nav->arrived)
        return false;
    nav->arrived = false;
    return true;
}
void navFastFor(uint32_t ms)
{
    if (nav)
        nav->fastUntil = millis() + ms;
}

uint32_t gpsIntervalMs(uint32_t configuredMs)
{
    configuredMs = autoGpsMs(configuredMs); // Energieprofil „Automatisch“
    bool fast = nav && (nav->tgt.kind != TARGET_NONE || (int32_t)(nav->fastUntil - millis()) > 0);
    if (fast && configuredMs > GPS_FAST_MS)
        return GPS_FAST_MS;
    if (nav && nav->trackOn && configuredMs > 10000) // Track: alle 10 s ein Punkt
        return 10000;
    return configuredMs;
}

bool navAddHere(std::string &nameOut)
{
    if (!localPosition.latitude_i && !localPosition.longitude_i)
        return false;
    return navAddAt(nullptr, localPosition.latitude_i, localPosition.longitude_i, nameOut);
}
bool navAddAt(const char *name, int32_t lat, int32_t lon, std::string &nameOut)
{
    meshtastic_Waypoint wp = meshtastic_Waypoint_init_zero;
    wp.id = (uint32_t)random(1, 0x7fffffff);
    wp.has_latitude_i = wp.has_longitude_i = true;
    wp.latitude_i = lat;
    wp.longitude_i = lon;
    uint32_t t = getValidTime(RTCQualityDevice, true);
    if (name)
        snprintf(wp.name, sizeof(wp.name), "%s", name);
    else if (t) {
        time_t tt = t;
        struct tm tm;
        localtime_r(&tt, &tm);
        snprintf(wp.name, sizeof(wp.name), "WP %02d.%02d. %02d:%02d", tm.tm_mday, tm.tm_mon + 1, tm.tm_hour, tm.tm_min);
    } else
        snprintf(wp.name, sizeof(wp.name), "WP %u", (unsigned)(waypointStore.getWaypoints().size() + 1));
    meshtastic_MeshPacket p = meshtastic_MeshPacket_init_zero;
    p.which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    p.decoded.portnum = meshtastic_PortNum_WAYPOINT_APP;
    p.decoded.payload.size =
        pb_encode_to_bytes(p.decoded.payload.bytes, sizeof(p.decoded.payload.bytes), &meshtastic_Waypoint_msg, &wp);
    p.from = nodeDB->getNodeNum();
    p.rx_time = t;
    p.has_rx_time = t != 0;
    if (!p.decoded.payload.size || !waypointStore.addFromPacket(p, true))
        return false;
    nameOut = wp.name;
    return true;
}
bool navRemoveWaypoint(uint32_t id)
{
    if (nav && nav->tgt.kind == TARGET_WAYPOINT && nav->tgt.id == id)
        navClear();
    return waypointStore.removeWaypoint(id);
}

// ---------- Routen ----------
static void cleanName(char *n)
{
    for (char *c = n; *c; c++)
        if (*c == '|' || *c == '\n' || *c == '\r' || (c == n && *c == '#'))
            *c = ' ';
}

const std::vector<Route> &navRoutes()
{
    static std::vector<Route> none;
    if (!nav)
        return none;
    if (nav->rtesLoaded)
        return nav->rtes;
    nav->rtesLoaded = true;
    nav->rtes.clear();
#ifdef FSCom
    concurrency::LockGuard g(spiLock);
    File f = FSCom.open(ROUTES_PATH, FILE_O_READ);
    if (!f)
        return nav->rtes;
    char line[64];
    size_t n = 0;
    auto take = [&]() {
        line[n] = 0;
        n = 0;
        if (line[0] == '#') {
            if (nav->rtes.size() < ROUTES_MAX) {
                nav->rtes.emplace_back();
                strncpy(nav->rtes.back().name, line + 1, sizeof(nav->rtes.back().name) - 1);
            }
            return;
        }
        char *a = strchr(line, '|'), *b = a ? strchr(a + 1, '|') : nullptr;
        if (!b || nav->rtes.empty() || nav->rtes.back().pts.size() >= ROUTE_MAX)
            return;
        *a = 0;
        RoutePoint w;
        strncpy(w.name, line, sizeof(w.name) - 1);
        w.lat = strtol(a + 1, nullptr, 10);
        w.lon = strtol(b + 1, nullptr, 10);
        if (w.lat || w.lon)
            nav->rtes.back().pts.push_back(w);
    };
    while (f.available()) {
        int c = f.read();
        if (c < 0)
            break;
        if (c == '\r')
            continue;
        if (c == '\n' || n >= sizeof(line) - 1)
            take();
        else
            line[n++] = (char)c;
    }
    if (n)
        take();
    f.close();
#endif
    return nav->rtes;
}

static bool saveRoutes()
{
#ifdef FSCom
    concurrency::LockGuard g(spiLock);
    FSCom.mkdir("/kira");
    FSCom.remove(ROUTES_PATH);
    if (nav->rtes.empty())
        return true;
    File f = FSCom.open(ROUTES_PATH, FILE_O_WRITE);
    if (!f)
        return false;
    char b[64];
    for (const Route &r : nav->rtes) {
        snprintf(b, sizeof(b), "#%s\n", r.name);
        f.print(b);
        for (const RoutePoint &w : r.pts) {
            snprintf(b, sizeof(b), "%s|%ld|%ld\n", w.name, (long)w.lat, (long)w.lon);
            f.print(b);
        }
    }
    f.flush();
    f.close();
    return true;
#else
    return false;
#endif
}

static void stopRouteIf(int no) // -1 = jede
{
    if (nav->rteNo >= 0 && (no < 0 || no == nav->rteNo)) {
        nav->rteNo = nav->rteIdx = -1;
        nav->tgt = Target();
    }
}

void routeBegin(const char *name)
{
    if (!nav)
        return;
    nav->rteBuf = Route();
    strncpy(nav->rteBuf.name, name && *name ? name : "Route", sizeof(nav->rteBuf.name) - 1);
    cleanName(nav->rteBuf.name);
}

bool routeAdd(const char *name, int32_t lat, int32_t lon)
{
    if (!nav || nav->rteBuf.pts.size() >= ROUTE_MAX || (!lat && !lon))
        return false;
    RoutePoint w;
    strncpy(w.name, name, sizeof(w.name) - 1);
    cleanName(w.name);
    w.lat = lat;
    w.lon = lon;
    nav->rteBuf.pts.push_back(w);
    return true;
}

int routeCommit()
{
    if (!nav || !nav->rteBuf.name[0])
        return -1;
    navRoutes();
    int no = -1;
    for (size_t i = 0; i < nav->rtes.size(); i++)
        if (!strcmp(nav->rtes[i].name, nav->rteBuf.name))
            no = (int)i;
    if (no < 0) {
        if (nav->rtes.size() >= ROUTES_MAX)
            return -1;
        nav->rtes.push_back(nav->rteBuf);
        no = (int)nav->rtes.size() - 1;
    } else {
        stopRouteIf(no);
        nav->rtes[no] = nav->rteBuf;
    }
    nav->rteBuf = Route();
    return saveRoutes() ? (int)nav->rtes[no].pts.size() : -1;
}

bool routeDelete(const char *name)
{
    if (!nav)
        return false;
    navRoutes();
    if (!name || !*name) {
        stopRouteIf(-1);
        nav->rtes.clear();
        return saveRoutes();
    }
    for (size_t i = 0; i < nav->rtes.size(); i++)
        if (!strcmp(nav->rtes[i].name, name)) {
            stopRouteIf((int)i);
            if (nav->rteNo > (int)i)
                nav->rteNo--;
            nav->rtes.erase(nav->rtes.begin() + i);
            return saveRoutes();
        }
    return false;
}

bool navStartRoute(size_t no, size_t from)
{
    if (!nav)
        return false;
    navRoutes();
    if (no >= nav->rtes.size() || from >= nav->rtes[no].pts.size())
        return false;
    nav->rteNo = (int)no;
    nav->rteIdx = (int)from;
    nav->arrived = false;
    nav->aimRoute();
    return true;
}
int navRouteNo()
{
    return nav ? nav->rteNo : -1;
}
int navRouteIdx()
{
    return nav ? nav->rteIdx : -1;
}
bool navLegChanged()
{
    if (!nav || !nav->legFlag)
        return false;
    nav->legFlag = false;
    return true;
}

// ---------- Track ----------
bool trackOn()
{
    return nav && nav->trackOn;
}
bool setTracking(bool on)
{
    if (!nav)
        return false;
    if (on && !nav->trackOn) { // immer ein neuer Track
        int id = trackNew(getValidTime(RTCQualityDevice, true));
        if (id < 0)
            return false;
        nav->trackId = id;
        nav->trackLat = nav->trackLon = 0;
        nav->trackMs = 0;
        nav->trackOn = true;
    } else if (!on && nav->trackOn) {
        nav->trackOn = false;
        trackFlush();
        if (runningTrackPoints() == 0) // leer: nicht behalten
            trackDelete((uint16_t)nav->trackId);
        nav->trackId = -1;
    }
    return true;
}
int runningTrack()
{
    return nav && nav->trackOn ? nav->trackId : -1;
}
uint32_t runningTrackPoints()
{
    if (!nav || nav->trackId < 0)
        return 0;
    for (const TrackInfo &t : trackList())
        if (t.id == nav->trackId)
            return t.points;
    return 0;
}

float distanceTo(int32_t lat, int32_t lon)
{
    if ((!localPosition.latitude_i && !localPosition.longitude_i) || (!lat && !lon))
        return -1;
    return GeoCoord::latLongToMeter(localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7, lat * 1e-7, lon * 1e-7);
}

std::string formatDistance(float m)
{
    char b[16];
    if (m < 0)
        return "?";
    if (m < 1000)
        snprintf(b, sizeof(b), "%d m", (int)(m + 0.5f));
    else if (m < 10000)
        snprintf(b, sizeof(b), "%d,%d km", (int)(m / 1000), (int)((int)m % 1000) / 100);
    else
        snprintf(b, sizeof(b), "%d km", (int)(m / 1000 + 0.5f));
    return b;
}

} // namespace ThinkKira
#endif
