// ThinkKira – Navigation: Kompass aus GPS-Kurs, Wegpunkte, Ziel, Ankunft, Track-Aufzeichnung.
// Dateien in LittleFS: /kira/wp.txt (name|lat_i|lon_i|zeit je Zeile), /kira/target.txt, /kira/track.txt (lat_i,lon_i,zeit)
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "concurrency/OSThread.h"
#include "mesh/SinglePortModule.h"
#include <stdint.h>
#include <string>
#include <vector>

namespace ThinkKira
{

struct Waypoint {
    char name[20] = {0};
    int32_t lat = 0, lon = 0; // 1e-7 Grad
    uint32_t time = 0;        // Unix-Zeit, 0 = unbekannt
};

enum TargetKind : uint8_t { TARGET_NONE = 0, TARGET_POINT = 1, TARGET_NODE = 2, TARGET_LIVE = 3 }; // LIVE: Gerät auf der Live-Seite (per WLAN)

struct Target {
    TargetKind kind = TARGET_NONE;
    char name[20] = {0};
    int32_t lat = 0, lon = 0;
    uint32_t node = 0; // bei Knoten: Position wird laufend aus der Knotenliste übernommen
};

constexpr int WP_MAX = 64;
constexpr int ROUTE_MAX = 40;
constexpr size_t ROUTES_MAX = 12;

struct Route {
    char name[20] = {0};
    std::vector<Waypoint> pts;
};
constexpr float MIN_SPEED_KMH = 1.5f;

struct NavInfo {
    bool havePos = false;      // eigene GPS-Position
    bool moving = false;       // Kurs gültig (ab 1,5 km/h)
    float course = 0;          // Grad, 0 = Norden (zuletzt gültiger Wert)
    float speedKmh = 0;        // geglättet
    bool haveTarget = false;
    float distance = 0;        // m
    float bearing = 0;         // Grad zum Ziel
    uint32_t etaSec = 0;       // 0 = unbekannt
    uint8_t src = 0;           // Ziel-Position bei Geräten: 0 fest, 1 Live-Seite (WLAN), 2 Funk (Mesh/SOS-Text)
    uint32_t srcAge = 0;       // s seit dieser Position (0 = unbekannt)
};

class KiraNav : private concurrency::OSThread
{
  public:
    KiraNav();
    const NavInfo &info() const { return nav; }
    const Target &target() const { return tgt; }
    void setTarget(const Target &t);
    void clearTarget();
    // Pause: Ziel bleibt, aber keine Ankunft/Weiterschalten und kein schnelles GPS
    bool paused() const { return pauseOn; }
    void setPaused(bool on) { pauseOn = on && tgt.kind != TARGET_NONE; rev++; }

    const std::vector<Waypoint> &waypoints();
    bool addWaypoint(const char *name, int32_t lat, int32_t lon, uint32_t time); // speichert
    bool addHere(std::string &nameOut);                                      // an eigener Position
    bool removeWaypoint(size_t i);
    bool clearWaypoints();
    bool renameWaypoint(size_t i, const char *name);
    bool sendWaypointToMesh(size_t i);
    std::vector<size_t> waypointsByDistance();

    // Tracks (ab 0.8.3): jede Aufzeichnung ist ein eigener Track /kira/trk<id>.txt, höchstens MAX_TRACKS (älteste fällt weg)
    static constexpr size_t MAX_TRACKS = 5;
    struct TrackInfo {
        uint16_t id;
        uint32_t start;  // Ortszeit (Epoche) des ersten Punkts bzw. des Starts, 0 = unbekannt
        uint32_t points;
    };
    bool tracking() const { return trackOn; }
    void setTracking(bool on);                     // an = immer neuer Track
    uint32_t trackPoints() const;                  // des laufenden bzw. neuesten Tracks
    const std::vector<TrackInfo> &tracks() const { return trks; }
    int latestTrack() const;                       // id des laufenden bzw. neuesten Tracks, -1 = keiner
    int runningTrack() const { return trackOn ? trackId : -1; }
    bool deleteTrack(uint16_t id);
    bool clearTrack();                             // alle Tracks löschen
    std::string trackChunk(size_t offset, size_t len, int id = -1); // Teil der Track-Datei (leer = Ende), -1 = neuester

    // Routen (aus der Karte, mit Namen): Punkte nacheinander in Luftlinie ansteuern, am Punkt automatisch weiter
    const std::vector<Route> &routes();
    void routeBegin(const char *name);                         // Hochladen beginnt
    bool routeAdd(const char *name, int32_t lat, int32_t lon); // Punkt in den Puffer
    int routeCommit();                                         // speichert (gleicher Name = ersetzen); Punkte oder -1
    bool routeDelete(const char *name);                        // "" = alle
    bool startRoute(size_t no, size_t from = 0);
    int routeIndex() const { return rteIdx; } // angesteuerter Punkt, -1 = keine Route aktiv
    int activeRoute() const { return rteNo; }
    bool legFlag = false;
    bool safeStart = false; // beim Start Zweittaste gehalten: Navigationsdaten verworfen                                      // Zwischenpunkt erreicht → Oberfläche zeigt Hinweis

    uint16_t arrivalRadius = 20; // m (Einstellung „arrive“)
    uint8_t rev = 0;             // ändert sich bei neuen Daten → Oberfläche zeichnet neu
    bool arrivedFlag = false;    // Oberfläche zeigt „Ziel erreicht“ und setzt zurück

  private:
    int32_t runOnce() override;
    void loadWaypoints();
    bool saveWaypoints();
    void loadTarget();
    void saveTarget();
    void onArrived();
    void loadRoute();
    void aimRoute(); // Ziel = aktueller Routenpunkt
    void saveRoutePos();
    bool saveRoutes();
    void stopRouteIf(int no); // -1 = jede

    NavInfo nav;
    Target tgt;
    bool pauseOn = false;
    std::vector<Waypoint> wps;
    bool wpLoaded = false;
    int32_t lastLat = 0, lastLon = 0;
    uint32_t lastFixMs = 0;
    void loadTracks();
    bool trackOn = false;
    uint16_t trackId = 0;
    std::vector<TrackInfo> trks;
    int32_t trackLat = 0, trackLon = 0;
    uint32_t trackMs = 0;
    std::vector<Waypoint> rte; // Punkte der laufenden Route
    std::vector<Route> rtes;
    Route rteBuf;
    int16_t rteNo = -1;
    bool rteLoaded = false;
    int16_t rteIdx = -1;
};

// Empfängt Meshtastic-Wegpunkte (App oder Mesh) und legt sie als eigene Wegpunkte ab
class KiraWaypointRx : public SinglePortModule
{
  public:
    KiraWaypointRx();

  protected:
    ProcessMessage handleReceived(const meshtastic_MeshPacket &mp) override;
};

extern KiraNav *kiraNav;
std::string formatDistance(float m); // „850 m“, „1,2 km“ (bei Einheiten „imperial“: ft/mi)
// Anzeige nach den Meshtastic-Einstellungen Einheiten und 12-Stunden-Uhr (ab 0.8.26 überall)
bool imperialUnits();
std::string formatSpeed(float kmh);       // „4,2 km/h“ bzw. „2.6 mph“
std::string formatAltitude(float m);      // „42 m“ bzw. „138 ft“
std::string formatClock(int h, int m, bool suffix = true); // „16:05“ bzw. „4:05 PM“ (suffix = AM/PM anhängen)

} // namespace ThinkKira
