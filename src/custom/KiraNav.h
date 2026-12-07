// ThinkKiraGAT – Navigation: Ziel (Wegpunkt oder Knoten), Entfernung, Richtung, Kurs aus GPS, Ankunft.
// Wegpunkte liegen im Meshtastic-Wegpunktspeicher (WaypointStore): von der App oder aus dem Funk empfangene sind dabei.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

namespace ThinkKira
{

struct NavInfo {
    bool havePos = false;  // eigene GPS-Position
    bool moving = false;   // Kurs gültig (ab 1,5 km/h)
    float course = 0;      // Grad, 0 = Norden
    float speedKmh = 0;    // geglättet
    bool haveTarget = false;
    float distance = 0;    // m
    float bearing = 0;     // Grad zum Ziel
    uint32_t etaSec = 0;   // 0 = unbekannt
};

enum TargetKind : uint8_t { TARGET_NONE = 0, TARGET_WAYPOINT = 1, TARGET_NODE = 2 };

struct Target {
    TargetKind kind = TARGET_NONE;
    char name[30] = {0};
    int32_t lat = 0, lon = 0;
    uint32_t id = 0; // Wegpunkt-ID oder Knotennummer
};

const NavInfo &navInfo();
const Target &navTarget();
void navSetWaypoint(uint32_t id);
void navSetNode(uint32_t num);
void navSetPoint(const char *name, int32_t lat, int32_t lon); // z. B. Position aus einem SOS
void navClear();
bool navArrived(); // einmal true nach Ankunft (Ziel ist dann weg)
bool navAddHere(std::string &nameOut);
bool navAddAt(const char *name, int32_t lat, int32_t lon, std::string &nameOut); // name nullptr = mit Uhrzeit
bool navRemoveWaypoint(uint32_t id);
void navFastFor(uint32_t ms); // GPS schnell, z. B. solange die Navi-Seite offen ist
void navBegin();
uint32_t gpsIntervalMs(uint32_t configuredMs); // Hook in GPS.cpp
// Routen (aus der Karte, mit Namen, wie ThinkKiraM5): Punkte nacheinander in Luftlinie ansteuern, am Punkt automatisch weiter.
// Gespeichert in /kira/routes.txt („#Name“, dann „name|lat_i|lon_i“ je Punkt).
constexpr size_t ROUTE_MAX = 40;
constexpr size_t ROUTES_MAX = 12;
struct RoutePoint {
    char name[20] = {0};
    int32_t lat = 0, lon = 0;
};
struct Route {
    char name[20] = {0};
    std::vector<RoutePoint> pts;
};
const std::vector<Route> &navRoutes();
void routeBegin(const char *name);
bool routeAdd(const char *name, int32_t lat, int32_t lon);
int routeCommit();                    // Punkte oder -1
bool routeDelete(const char *name);   // "" = alle
bool navStartRoute(size_t no, size_t from = 0);
int navRouteNo();                     // -1 = keine Route aktiv
int navRouteIdx();
bool navLegChanged();                 // einmal true, wenn der nächste Routenpunkt dran ist

// Track-Aufzeichnung (im internen Flash, siehe KiraTrack.h)
bool trackOn();
bool setTracking(bool on);            // false = kein Speicher
int runningTrack();                   // id oder -1
uint32_t runningTrackPoints();

std::string formatDistance(float m);           // „850 m“, „1,2 km“
float distanceTo(int32_t lat, int32_t lon);    // m, -1 = keine eigene Position

} // namespace ThinkKira
