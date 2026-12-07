// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && !HAS_SCREEN
#include "KiraNav.h"
#include "KiraPower.h"
#include "KiraSettings.h"
#include "NodeDB.h"
#include "RTC.h"
#include "WaypointStore.h"
#include "concurrency/OSThread.h"
#include "gps/GeoCoord.h"
#include "mesh-pb-constants.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace ThinkKira
{

static constexpr float MIN_SPEED_KMH = 1.5f;
static constexpr float ARRIVE_M = 20;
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
    bool arrived = false;
    uint32_t fastUntil = 0;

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
            if (tgt.kind == TARGET_WAYPOINT && nav.distance <= ARRIVE_M) {
                arrived = true;
                tgt = Target();
                nav.haveTarget = false;
            }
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
    nav->fastUntil = millis() + 60000;
}
void navClear()
{
    if (nav)
        nav->tgt = Target();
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
    return fast && configuredMs > GPS_FAST_MS ? GPS_FAST_MS : configuredMs;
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
