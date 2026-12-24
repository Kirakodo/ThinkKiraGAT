// ThinkKira – Textkonsole, siehe KiraCli.h. Datei ist in M5, SX und GAT gleich.
// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA) || (defined(THINKKIRA_GAT) && !HAS_SCREEN)
#include "BluetoothStatus.h"
#include "GPSStatus.h"
#include "KiraCli.h"
#include "KiraPower.h"
#include "KiraSettings.h"
#include "MeshRadio.h"
#include "MeshService.h"
#include "NodeDB.h"
#include "PowerStatus.h"
#include "main.h"
#include "memGet.h"
#include "mesh/RadioLibInterface.h"
#include "mesh/Throttle.h"
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#ifdef THINKKIRA_GAT
#include "KiraNav.h"
#include "KiraTrack.h"
#include "KiraWeather.h"
#define KIRA_CLI_VERSION THINKKIRA_GAT_VERSION
#define KIRA_CLI_KURZ "GAT"
#define KIRA_CLI_BOARD "GAT562 30S T9"
#else
#include "KiraLang.h"
#include "KiraLive.h"
#include "KiraModule.h"
#include "KiraRadio.h"
#include "KiraSystem.h"
#include "KiraUpdate.h"
#ifndef THINKKIRA_SX
#include "KiraWeatherPage.h"
#endif
#include "KiraWifi.h"
#include "custom/features.h"
#if HAS_WIFI
#include <WiFi.h>
#endif
#define KIRA_CLI_VERSION THINKKIRA_VERSION
#ifdef THINKKIRA_SX
#define KIRA_CLI_KURZ "SX"
#define KIRA_CLI_BOARD "LoRa V4 Kit"
#else
#define KIRA_CLI_KURZ "M5"
#define KIRA_CLI_BOARD "Elecrow ThinkNode M5"
#endif
#endif

namespace ThinkKira
{

static bool en()
{
#ifdef THINKKIRA_GAT
    return settings().lang == 1;
#else
    return english();
#endif
}
static const char *L(const char *de, const char *enText)
{
    return en() ? enText : de;
}
static const char *yes(bool b)
{
    return b ? L("an", "on") : L("aus", "off");
}

static void row(CliOut out, const char *name, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void row(CliOut out, const char *name, const char *fmt, ...)
{
    char b[190];
    int n = *name ? snprintf(b, sizeof(b), "%s\t", name) : 0;
    va_list a;
    va_start(a, fmt);
    vsnprintf(b + n, sizeof(b) - n, fmt, a);
    va_end(a);
    out(b);
}

// ---------- Befehle ----------
enum Cmd : uint8_t {
    C_HELP, C_INFO, C_STATUS, C_VERSION, C_UPDATE, C_REBOOT, C_NODES, C_RADIO, C_FIND, C_LIVE, C_MQTT, C_MODE, C_LANG,
    C_GPS, C_WIFI, C_AP, C_PING, C_WX, C_TRACK
};
struct CmdInfo {
    Cmd id;
    const char *names; // erster Name steht in der Hilfe, alle gelten
    const char *arg;
    const char *de, *en;
};
static const CmdInfo CMDS[] = {
    {C_HELP, "help hilfe ?", "", "diese Liste", "this list"},
    {C_INFO, "info", "", "Gerät, Version, Speicher", "device, version, memory"},
    {C_STATUS, "status power akku", "", "Akku, Funk, Verbindungen", "battery, radio, connections"},
    {C_VERSION, "version", "", "installierte Version", "installed version"},
#ifdef THINKKIRA_GAT
    {C_UPDATE, "update upd", "", "Version und wie ein Update geht", "version and how to update"},
#else
    {C_UPDATE, "update upd", " [start]", "neue Version suchen, mit start installieren", "look for a new version, start installs it"},
#endif
    {C_REBOOT, "neustart reboot restart", "", "Gerät neu starten", "restart the device"},
    {C_NODES, "nodes knoten", "", "Geräte im Funknetz", "devices in the mesh"},
    {C_RADIO, "funk radio stats", "", "Funk-Statistik", "radio statistics"},
    {C_FIND, "suchen find", " [aus]", "Gerät meldet sich 30 Sekunden", "device signals for 30 seconds"},
    {C_LIVE, "live", " [an|aus]", "Live-Standort", "live location"},
    {C_MQTT, "mqtt", "", "Stand von MQTT", "MQTT state"},
    {C_MODE, "modus mode", " [kira|meshtastic]", "Funkmodus, ändern startet neu", "radio mode, changing it restarts"},
    {C_LANG, "sprache lang", " [de|en]", "Sprache am Gerät", "language on the device"},
// ab hier nur auf diesem Gerät
#ifndef THINKKIRA_SX
    {C_GPS, "gps pos", "", "Satelliten und Position", "satellites and position"},
#endif
#ifndef THINKKIRA_GAT
    {C_WIFI, "wlan wifi", "", "WLAN und gemerkte Netze", "Wi-Fi and saved networks"},
#ifdef THINKKIRA_SX
    {C_AP, "ap", "", "eigenes WLAN des Geräts", "the device's own Wi-Fi"},
#endif
    {C_PING, "ping", "", "Reichweitentest an Nachbarn", "range test to neighbours"},
#endif
#ifndef THINKKIRA_SX
    {C_WX, "wetter wx", "", "Stand vom Wetter", "weather state"},
#endif
#ifdef THINKKIRA_GAT
    {C_TRACK, "track", " [an|aus]", "Track-Aufzeichnung", "track recording"},
#endif
};
constexpr Cmd LAST_COMMON = C_LANG;

static bool isWord(const char *names, const char *w, size_t n)
{
    for (const char *p = names; *p;) {
        const char *e = strchr(p, ' ');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len == n && !strncasecmp(p, w, n))
            return true;
        p += len + (e ? 1 : 0);
    }
    return false;
}
static bool isOn(const char *a)
{
    return isWord("an on ein 1", a, strlen(a));
}
static bool isOff(const char *a)
{
    return isWord("aus off 0", a, strlen(a));
}

static void help(CliOut out)
{
    out(L("Auf jedem Gerät", "On every device"));
    bool own = false;
    for (const CmdInfo &c : CMDS) {
        if (!own && c.id > LAST_COMMON) {
            own = true;
            row(out, "", L("Zusätzlich beim %s", "Extra on the %s"), KIRA_CLI_KURZ);
        }
        std::string name(c.names, strcspn(c.names, " "));
        name += c.arg;
        row(out, name.c_str(), "%s", L(c.de, c.en));
    }
}

static void uptime(char *b, size_t n)
{
    unsigned long m = millis() / 60000;
    if (m >= 1440)
        snprintf(b, n, L("%lu Tage %lu Std.", "%lu d %lu h"), m / 1440, m / 60 % 24);
    else
        snprintf(b, n, L("%lu Std. %lu Min.", "%lu h %lu min"), m / 60, m % 60);
}

static void info(CliOut out)
{
    row(out, L("Gerät", "Device"), "ThinkKira %s (%s)", KIRA_CLI_KURZ, KIRA_CLI_BOARD);
    row(out, "Name", "%s (%s)", owner.long_name, owner.short_name);
    row(out, L("Mesh-Nummer", "Mesh number"), "!%08lx", (unsigned long)nodeDB->getNodeNum());
    row(out, "Firmware", "ThinkKira %s", KIRA_CLI_VERSION);
    row(out, L("Basis", "Based on"), "Meshtastic %s", optstr(APP_VERSION));
#ifndef THINKKIRA_GAT
    SystemInfo i;
    collectSystemInfo(i);
#ifndef THINKKIRA_SX
    row(out, "GPS", "%s", gpsVersionText(i.gpsV2));
#endif
    row(out, "Flash", "%lu MB", (unsigned long)(i.flashPhysical >> 20));
    row(out, L("Dateien", "Files"), L("%lu von %lu KB belegt", "%lu of %lu KB used"), (unsigned long)(i.fsUsed / 1024),
        (unsigned long)(i.fsTotal / 1024));
#endif
    row(out, L("Freier RAM", "Free RAM"), "%lu KB", (unsigned long)(memGet.getFreeHeap() / 1024));
}

static void gpsRow(CliOut out)
{
#ifndef THINKKIRA_SX
    if (config.position.gps_mode != meshtastic_Config_PositionConfig_GpsMode_ENABLED)
        row(out, "GPS", "%s", L("aus", "off"));
    else if (gpsStatus && gpsStatus->getHasLock())
        row(out, "GPS", L("Position gefunden, %u Satelliten", "fix, %u satellites"), (unsigned)gpsStatus->getNumSatellites());
    else
        row(out, "GPS", L("keine Position, %u Satelliten", "no fix, %u satellites"), gpsStatus ? (unsigned)gpsStatus->getNumSatellites() : 0u);
#endif
}

static void wifiRow(CliOut out)
{
#if !defined(THINKKIRA_GAT) && HAS_WIFI
    if (!config.network.wifi_enabled)
        row(out, "WLAN", "%s", L("aus", "off"));
    else if (WiFi.status() == WL_CONNECTED)
        row(out, "WLAN", "%s, %s, %d dBm", wifiCurrent().c_str(), WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
    else
        row(out, "WLAN", "%s", L("nicht verbunden", "not connected"));
#endif
}

static void liveRow(CliOut out)
{
    const Settings &s = settings();
    if (!s.liveOn)
        row(out, "Live", "%s", L("aus", "off"));
    else
#ifdef THINKKIRA_GAT
        row(out, "Live", L("an, alle %u s, sendet über Programm oder App", "on, every %u s, sent by the program or app"), (unsigned)s.liveEvery);
#else
        row(out, "Live", L("an, alle %u s, %s", "on, every %u s, %s"), (unsigned)s.liveEvery, liveStatus().c_str());
#endif
}

static void mqttRow(CliOut out)
{
#if !MESHTASTIC_EXCLUDE_MQTT
    if (moduleConfig.mqtt.enabled) {
        const unsigned st = mqttState();
        row(out, "MQTT", "%s", st == 2 ? L("an, läuft über Programm oder App", "on, runs through the program or app")
                               : st    ? L("verbunden", "connected")
                                       : L("an, nicht verbunden", "on, not connected"));
        return;
    }
#endif
    row(out, "MQTT", "%s", L("aus", "off"));
}

static void nodesRow(CliOut out)
{
    row(out, L("Knoten", "Nodes"), L("%u bekannt, %u online", "%u known, %u online"), (unsigned)nodeDB->getNumMeshNodes(),
        (unsigned)nodeDB->getNumOnlineMeshNodes());
}

static void status(CliOut out)
{
    char b[48];
    if (powerStatus && powerStatus->getHasBattery()) {
        const int mv = powerStatus->getBatteryVoltageMv();
#ifdef THINKKIRA_GAT
        const unsigned pct = powerStatus->getBatteryChargePercent();
#else
        const unsigned pct = batteryShown();
#endif
        row(out, L("Akku", "Battery"), "%u %%, %d.%02d V%s", pct, mv / 1000, mv % 1000 / 10,
            powerStatus->getIsCharging() ? L(", lädt", ", charging") : powerStatus->getHasUSB() ? L(", am USB", ", on USB") : "");
    } else
        row(out, L("Akku", "Battery"), "%s", L("keiner, Strom über USB", "none, USB power"));
    row(out, L("Energie", "Power"), "%s", profileName(currentProfile()));
    row(out, L("Funk", "Radio"), "%s, %s", myRegion ? myRegion->name : "?", radioModeName(settings().radioMode));
    nodesRow(out);
    const bool bt = config.bluetooth.enabled;
    row(out, "Bluetooth", "%s",
        bt && bluetoothStatus && bluetoothStatus->getConnectionState() == meshtastic::BluetoothStatus::ConnectionState::CONNECTED
            ? L("verbunden", "connected")
            : yes(bt));
    wifiRow(out);
    gpsRow(out);
    liveRow(out);
    mqttRow(out);
    uptime(b, sizeof(b));
    row(out, L("Läuft seit", "Uptime"), "%s", b);
}

static void nodes(CliOut out)
{
    nodesRow(out);
    // die zuletzt gehörten zuerst, höchstens 10
    const uint32_t me = nodeDB->getNodeNum();
    uint32_t before = UINT32_MAX;
    for (int shown = 0; shown < 10;) {
        uint32_t best = 0;
        for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
            const meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
            if (n && n->num != me && n->last_heard < before && n->last_heard > best)
                best = n->last_heard;
        }
        if (!best)
            break;
        for (size_t i = 0; i < nodeDB->getNumMeshNodes() && shown < 10; i++) {
            const meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
            if (!n || n->num == me || n->last_heard != best)
                continue;
            char id[12];
            snprintf(id, sizeof(id), "!%08lx", (unsigned long)n->num);
            const unsigned long m = sinceLastSeen(n) / 60;
            row(out, id, L("%s, vor %lu %s", "%s, %lu %s ago"), n->long_name[0] ? n->long_name : "?", m < 120 ? m : m / 60, m < 120 ? L("Min.", "min") : L("Std.", "h"));
            shown++;
        }
        before = best;
    }
}

static void radio(CliOut out)
{
    row(out, L("Funkmodus", "Radio mode"), "%s", radioModeName(settings().radioMode));
    if (const RadioLibInterface *r = RadioLibInterface::instance) {
        row(out, L("Empfangen", "Received"), L("%lu gut, %lu fehlerhaft", "%lu good, %lu bad"), (unsigned long)r->rxGood, (unsigned long)r->rxBad);
        row(out, L("Gesendet", "Sent"), L("%lu, davon %lu weitergeleitet", "%lu, %lu of them relayed"), (unsigned long)r->txGood,
            (unsigned long)r->txRelay);
    }
#ifndef THINKKIRA_GAT
    const RadioStats &s = radioStats();
    const uint32_t now = millis();
    char id[12];
    for (const HeardPacket &h : s.heard) {
        if (!h.atMs)
            break;
        snprintf(id, sizeof(id), "!%08lx", (unsigned long)h.from);
        row(out, id, L("%d dBm, SNR %.1f, vor %lu s", "%d dBm, SNR %.1f, %lu s ago"), h.rssi, h.snr, (unsigned long)((now - h.atMs) / 1000));
    }
    if (s.pingsSent)
        row(out, L("Reichweite", "Range"), L("%lu Pings, %lu Antworten", "%lu pings, %lu replies"), (unsigned long)s.pingsSent,
            (unsigned long)s.pongsReceived);
    for (const RangeResult &r : s.range) {
        if (!r.atMs)
            break;
        snprintf(id, sizeof(id), "!%08lx", (unsigned long)r.from);
        row(out, id, L("Ping %lu: dort %d dBm, hier %d dBm", "Ping %lu: there %d dBm, here %d dBm"), (unsigned long)r.seq, r.rssiThem, r.rssiUs);
    }
#endif
}

static void live(CliOut out, const char *a)
{
    Settings &s = settings();
    if (isOn(a) && !s.liveUrl[0])
        return out(L("Erst die Adresse eintragen: Programm oder App, Gerät, Position, Live-Standort.",
                     "Enter the address first: program or app, Device, Position, Live location."));
    if (isOn(a) || isOff(a)) {
#ifdef THINKKIRA_GAT
        s.liveOn = isOn(a);
#else
        liveSet(isOn(a));
        s.uiRev++;
#endif
        saveSettings();
    }
    liveRow(out);
    if (s.liveName[0])
        row(out, "Name", "%s", s.liveName);
    if (s.liveUrl[0]) // nur der Server: in der Adresse kann ein Schlüssel stehen
        row(out, "Server", "%.*s", (int)(strstr(s.liveUrl, "://") ? strcspn(strstr(s.liveUrl, "://") + 3, "/?") : 0),
            strstr(s.liveUrl, "://") ? strstr(s.liveUrl, "://") + 3 : "");
}

static void mode(CliOut out, const char *a)
{
    Settings &s = settings();
    if (*a) {
        const bool kira = !strcasecmp(a, "kira");
        if (!kira && strcasecmp(a, "meshtastic"))
            return out(L("Möglich: modus kira oder modus meshtastic", "Possible: mode kira or mode meshtastic"));
        const RadioMode want = kira ? RADIO_KIRA : RADIO_MESHTASTIC;
        if (want != s.radioMode) {
            s.radioMode = want;
            saveSettings();
            rebootAtMsec = millis() + 2000;
            row(out, L("Funkmodus", "Radio mode"), "%s", radioModeName(want));
            return out(L("Neustart in 2 Sekunden.", "Restart in 2 seconds."));
        }
    }
    row(out, L("Funkmodus", "Radio mode"), "%s", radioModeName(s.radioMode));
}

static void lang(CliOut out, const char *a)
{
    const bool e = !strcasecmp(a, "en"), d = !strcasecmp(a, "de");
    if (*a && !e && !d)
        return out(L("Möglich: sprache de oder sprache en", "Possible: lang de or lang en"));
    if (*a && e != en()) {
#ifdef THINKKIRA_GAT
        setLang(e);
#else
        setEnglish(e);
#endif
    }
    row(out, L("Sprache", "Language"), "%s", L("Deutsch", "English"));
}

#ifndef THINKKIRA_SX
static void gps(CliOut out)
{
    gpsRow(out);
    if (localPosition.latitude_i || localPosition.longitude_i)
        row(out, "Position", "%.5f, %.5f", localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7);
    else
        row(out, "Position", "%s", L("noch keine", "none yet"));
}

static void wx(CliOut out)
{
#ifdef THINKKIRA_GAT
    const Weather &w = weather();
    if (!w.valid)
        return row(out, L("Wetter", "Weather"), "%s", L("noch keins geholt", "none fetched yet"));
    if (w.temp != WX_NONE)
        row(out, L("Wetter", "Weather"), "%d °C, %s", (int)w.temp, w.desc);
#else
    if (!weatherConfigured())
        return row(out, L("Wetter", "Weather"), "%s", L("nicht eingerichtet", "not set up"));
    const Weather w = weatherData();
    if (!w.have)
        return row(out, L("Wetter", "Weather"), "%s", weatherPageStatus().c_str());
    row(out, L("Wetter", "Weather"), "%.1f °C, %s", w.temp, w.desc);
#endif
    if (w.place[0])
        row(out, L("Ort", "Place"), "%s", w.place);
    if (w.rainText[0])
        row(out, L("Regen", "Rain"), "%s", w.rainText);
}
#endif

#ifndef THINKKIRA_GAT
static void wifi(CliOut out)
{
    wifiRow(out);
    for (const std::string &n : wifiSaved())
        row(out, L("Gemerkt", "Saved"), "%s", n.c_str());
}
#else
static void track(CliOut out, const char *a)
{
    if ((isOn(a) || isOff(a)) && !setTracking(isOn(a)))
        out(L("Aufzeichnung geht nicht: Speicher voll.", "Recording failed: storage full."));
    if (trackOn())
        row(out, "Track", L("läuft, %lu Punkte", "recording, %lu points"), (unsigned long)runningTrackPoints());
    else
        row(out, "Track", "%s", L("aus", "off"));
    row(out, L("Gespeichert", "Stored"), "%u", (unsigned)trackList().size());
}
#endif

static void update(CliOut out, const char *a)
{
#ifdef THINKKIRA_GAT
    (void)a;
    row(out, L("Installiert", "Installed"), "ThinkKira %s", KIRA_CLI_VERSION);
    out(L("Das GAT hat kein WLAN. Updates laufen über Kabel oder Bluetooth: im Programm oder in der App unter Firmware.",
          "The GAT has no Wi-Fi. Update by cable or Bluetooth: in the program or app under Firmware."));
    out(nullptr);
#else
    const bool go = isWord("start go installieren install", a, strlen(a));
    if (*a && !go && !isWord("check suchen", a, strlen(a))) {
        out(L("Möglich: update oder update start", "Possible: update or update start"));
        return out(nullptr);
    }
    cliUpd(go, out); // meldet sich selbst fertig
#endif
}

#ifndef THINKKIRA_GAT
void cliUpdate(CliOut out, const char *state, const char *err)
{
    const char *neu = updateInfo().latest.c_str();
    if (!strcmp(state, "checking"))
        return out(L("Suche nach Updates …", "Looking for updates …"));
    if (!strcmp(state, "none"))
        row(out, "", L("ThinkKira %s ist aktuell.", "ThinkKira %s is up to date."), KIRA_CLI_VERSION);
    else if (!strcmp(state, "available")) {
        row(out, "", L("Neue Version %s, installiert ist %s.", "New version %s, installed is %s."), neu, KIRA_CLI_VERSION);
        out(L("Installieren mit: update start", "Install with: update start"));
    } else if (!strcmp(state, "start"))
        out(L("Update startet. Das Gerät lädt die Firmware und startet dann neu.", "Update starts. The device downloads the firmware, then restarts."));
    else
        row(out, "", L("Update geht gerade nicht: %s", "Update not possible right now: %s"), err && *err ? err : state);
    out(nullptr);
}
#endif

bool cliRun(const char *s, CliOut out)
{
    while (*s == ' ')
        s++;
    const size_t n = strcspn(s, " ");
    char arg[32];
    snprintf(arg, sizeof(arg), "%s", s + n + strspn(s + n, " "));
    for (char *e = arg + strlen(arg); e > arg && e[-1] == ' ';)
        *--e = 0;
    const CmdInfo *c = nullptr;
    for (const CmdInfo &x : CMDS)
        if (n && isWord(x.names, s, n))
            c = &x;
    if (!c)
        return false;
    switch (c->id) {
    case C_HELP:
        help(out);
        break;
    case C_INFO:
        info(out);
        break;
    case C_STATUS:
        status(out);
        break;
    case C_VERSION:
        row(out, "Firmware", "ThinkKira %s", KIRA_CLI_VERSION);
        break;
    case C_UPDATE:
        update(out, arg);
        return true;
    case C_REBOOT:
        rebootAtMsec = millis() + 2000;
        out(L("Neustart in 2 Sekunden.", "Restart in 2 seconds."));
        break;
    case C_NODES:
        nodes(out);
        break;
    case C_RADIO:
        radio(out);
        break;
    case C_FIND:
        cliFind(isOff(arg) ? 0 : 30);
        out(isOff(arg) ? L("Suchen beendet.", "Finding stopped.") : L("Das Gerät meldet sich 30 Sekunden lang.", "The device signals for 30 seconds."));
        break;
    case C_LIVE:
        live(out, arg);
        break;
    case C_MQTT:
        mqttRow(out);
        break;
    case C_MODE:
        mode(out, arg);
        break;
    case C_LANG:
        lang(out, arg);
        break;
#ifndef THINKKIRA_SX
    case C_GPS:
        gps(out);
        break;
    case C_WX:
        wx(out);
        break;
#endif
#ifdef THINKKIRA_GAT
    case C_TRACK:
        track(out, arg);
        break;
#else
    case C_WIFI:
        wifi(out);
        break;
#ifdef THINKKIRA_SX
    case C_AP:
        row(out, L("Eigenes WLAN", "Own Wi-Fi"), "%s", apStatus().c_str());
        break;
#endif
    case C_PING:
        out(kiraModule && kiraModule->sendPing() ? L("Ping gesendet. Antworten zeigt gleich: funk", "Ping sent. See replies with: radio")
                                                 : L("Ping nicht möglich.", "Ping not possible."));
        break;
#endif
    default:
        break;
    }
    out(nullptr);
    return true;
}

static void unknown(const char *line, CliOut out)
{
    row(out, "", L("„%.40s“ kennt dieses Gerät nicht. help zeigt alle Befehle.", "This device does not know \"%.40s\". help lists all commands."), line);
    out(nullptr);
}

// ---------- Port 287 ----------
static std::string buf;
static void portOut(const char *line)
{
    constexpr size_t MAX = 200; // passt sicher in ein Paket
    if (buf.size() && (!line || buf.size() + strlen(line) + 1 > MAX)) {
        cliSend(buf.c_str());
        buf.clear();
    }
    if (!line)
        return cliSend("c|end");
    buf += buf.empty() ? "c|" : "\n";
    buf += line;
}
bool cliPort(const char *line, bool any)
{
    if (cliRun(line, portOut))
        return true;
    if (any)
        unknown(line, portOut);
    return any;
}

// ---------- USB-Seriell ----------
static void serialOut(const char *line)
{
    if (!line)
        return;
    if (const char *t = strchr(line, '\t'))
        LOG_INFO("[Kira] %-14.*s %s", (int)(t - line), line, t + 1);
    else
        LOG_INFO("[Kira] %s", line);
}
bool cliSerial(const char *line, bool any)
{
    if (cliRun(*line ? line : "help", serialOut))
        return true;
    if (any)
        unknown(line, serialOut);
    return any;
}

#ifdef THINKKIRA_GAT
// Bekommt alle Bytes von USB, die nicht zu einem Meshtastic-Rahmen gehören (StreamAPI.cpp)
void consoleFeed(uint8_t c)
{
    static char line[64];
    static uint8_t len = 0;
    if (c == '\r' || c == '\n') {
        line[len] = 0;
        const char *s = line + strspn(line, " ");
        const bool kira = !strncmp(s, "kira", 4) && (!s[4] || s[4] == ' ');
        if (len)
            cliSerial(kira ? s + 4 + strspn(s + 4, " ") : s, kira);
        len = 0;
    } else if (c < 0x20 || c > 0x7e)
        len = 0;
    else if (len < sizeof(line) - 1)
        line[len++] = (char)c;
}
#endif

} // namespace ThinkKira
#endif
