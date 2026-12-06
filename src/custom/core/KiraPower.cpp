// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA
#include "KiraPower.h"
#include "KiraLive.h"
#include "KiraSettings.h"
#include "KiraGps.h"
#include "PowerStatus.h"
#include "NodeDB.h"
#include "configuration.h"
#include <algorithm>
#include "mesh/Throttle.h"

namespace ThinkKira
{
using GpsMode = meshtastic_Config_PositionConfig_GpsMode;

struct ProfileDef {
    const char *name, *info;
    GpsMode gps;
    uint32_t gpsEvery, sendEvery; // Sekunden
    bool bluetooth, sleep;        // sleep = Light-Sleep: CPU schläft, Funk und Tasten wecken
};

static const ProfileDef PROFILES[PROF_COUNT] = {
    {"Wandern", "GPS alle 30 s, Position alle 15 min, Bluetooth an", meshtastic_Config_PositionConfig_GpsMode_ENABLED, 30, 900, true,
     false},
    {"Basis", "GPS alle 5 min, Position alle 30 min, Bluetooth an", meshtastic_Config_PositionConfig_GpsMode_ENABLED, 300, 1800, true,
     false},
    {"Maximal sparen", "GPS aus, Bluetooth und WLAN aus, Schlafmodus (Funk und Tasten wecken)",
     meshtastic_Config_PositionConfig_GpsMode_DISABLED, 0, 3600, false, true},
    {"Automatik", "Passt GPS an: Navigation/Kompass/Karte 2 s, Bedienen 2 min, Ruhe einstellbar, Akku leer 30 min",
     meshtastic_Config_PositionConfig_GpsMode_ENABLED, 900, 1800, true, false},
    {"Nur Nachrichten", "GPS aus, Bluetooth an, Position nur stündlich. Nachrichten wie gewohnt",
     meshtastic_Config_PositionConfig_GpsMode_DISABLED, 0, 3600, true, false},
    // Tour (ab 0.8.16): lange unterwegs mit Track. GPS bleibt an, alles andere aus; Licht nur bei Taste
    {"Tour", "GPS alle 30 s, Bluetooth, WLAN und Licht aus. Für lange Touren mit Track",
     meshtastic_Config_PositionConfig_GpsMode_ENABLED, 30, 900, false, false},
};

const uint8_t PROFILE_ORDER[PROF_COUNT] = {PROF_AUTO, PROF_HIKE, PROF_TOUR, PROF_BASIC, PROF_MSG, PROF_SAVE};

const char *profileName(uint8_t p)
{
    return p < PROF_COUNT ? PROFILES[p].name : "Eigene Einstellungen";
}

const char *profileShort(uint8_t p)
{
    return p < PROF_COUNT ? PROFILES[p].info : "Von Hand oder per App eingestellt";
}

static bool matches(const ProfileDef &d)
{
    const auto &pos = config.position;
    return pos.gps_mode == d.gps && (d.gps != meshtastic_Config_PositionConfig_GpsMode_ENABLED || pos.gps_update_interval == d.gpsEvery) &&
           pos.position_broadcast_secs == d.sendEvery && // WLAN an schaltet Bluetooth aus (geht nicht gleichzeitig): zählt wie Bluetooth an
           (config.bluetooth.enabled || config.network.wifi_enabled) == d.bluetooth && config.power.is_power_saving == d.sleep;
}

uint8_t currentProfile()
{
    uint8_t p = settings().profile;
    return p < PROF_COUNT && matches(PROFILES[p]) ? p : PROF_CUSTOM;
}

bool profileBluetooth()
{
    uint8_t p = settings().profile;
    return p >= PROF_COUNT || PROFILES[p].bluetooth;
}

bool applyProfile(uint8_t p)
{
    if (p >= PROF_COUNT)
        return false;
    const ProfileDef &d = PROFILES[p];
    const bool noWifi = d.sleep || p == PROF_TOUR; // Tour: WLAN aus (kostet sonst dauerhaft Strom)
    bool reboot = config.bluetooth.enabled != d.bluetooth || config.power.is_power_saving != d.sleep ||
                  (noWifi && config.network.wifi_enabled);
    config.position.gps_mode = d.gps;
    if (d.gpsEvery)
        config.position.gps_update_interval = d.gpsEvery;
    config.position.position_broadcast_secs = d.sendEvery;
    config.position.position_broadcast_smart_enabled = true;
    config.bluetooth.enabled = d.bluetooth;
    config.power.is_power_saving = d.sleep;
    if (noWifi)
        config.network.wifi_enabled = false; // mit WLAN schläft das Gerät nie
    nodeDB->saveToDisk(SEGMENT_CONFIG);
    settings().profile = p;
    saveSettings();
    return reboot;
}

void autoProfileDefault()
{
    Settings &s = settings();
    if (s.autoMig)
        return;
    s.autoMig = 1;
    uint8_t cur = currentProfile();
    // Maximal sparen, Nur Nachrichten und eigene Einstellungen bleiben; ohne Neustart (Bluetooth an, kein Schlafmodus)
    bool fresh = s.profile == 0xFF && config.bluetooth.enabled && !config.power.is_power_saving;
    if (fresh || cur == PROF_HIKE || cur == PROF_BASIC) {
        applyProfile(PROF_AUTO);
        LOG_INFO("[Kira] Energiesparen: Automatik als Standard");
    } else
        saveSettings();
}

// Automatik: GPS-Takt je nach Tätigkeit (ohne Neustart, nur zur Laufzeit)
static uint32_t lastActive = 0;
static const char *state = "Ruhe: GPS alle 5 min";

void noteActivity()
{
    lastActive = millis() | 1;
}

// Akku-Anzeige. Die Meshtastic-Tabelle setzt 100 % erst bei 4,20 V; ein voll geladener Akku liegt nach Ladeende
// (und unter Last: Licht, Funk, GPS) eher bei 4,08–4,15 V. Bis 0.8.12 wurde nur der Bereich über 80 % gestreckt
// (doppelt so schnell): die Anzeige fiel nach dem Abstecken in kurzer Zeit von 100 auf 70–80 %.
// Ab 0.8.13: ganze Skala gleichmäßig (roh 90 % → 100 %), und ohne USB fällt die Anzeige höchstens 1 % pro Minute
// und steigt nicht wieder an (Spannungseinbrüche bei Last springen nicht mehr in die Anzeige).
// Am USB gilt der Akku als voll, wenn die Spannung über 4,0 V 10 Minuten lang nicht mehr steigt.
int batteryPercent()
{
    if (!powerStatus || !powerStatus->getHasBattery())
        return -1;
    int raw = powerStatus->getBatteryChargePercent();
    int pct = std::min(100, (raw * 100 + 45) / 90);
    static uint32_t sinceMs = 0, stepMs = 0;
    static int peakMv = 0, shown = -1;
    static bool full = false;
    int mv = powerStatus->getBatteryVoltageMv();
    const bool usb = powerStatus->getHasUSB();
    if (!usb || mv < 4000) {
        full = false;
        sinceMs = 0;
        peakMv = 0;
    } else if (!full) {
        if (!sinceMs || mv > peakMv + 10) { // steigt noch: Messfenster neu starten
            sinceMs = millis() | 1;
            peakMv = std::max(peakMv, mv);
        } else if (Throttle::hasElapsed(sinceMs, 10 * 60 * 1000)) {
            full = true;
        }
    }
    if (full)
        pct = 100;
    // Rohwert glätten (Mittel über ~2 min). Bis 0.8.16 setzte jeder Messwert über der Anzeige das 1-%-pro-Minute-
    // Zeitfenster zurück: bei schwankender Spannung blieb die Anzeige hängen (z. B. 94 %, nach Neustart 81 %).
    // Bis 0.8.22 lief die Rechnung nur, wenn jemand den Akku anzeigte (je Aufruf ein Schritt, „letzte 10 Minuten“ =
    // letzte 10 Aufrufe): bei Bildschirmschoner/selten neu gezeichnetem Bildschirm blieb die Anzeige stundenlang
    // auf dem alten Höchstwert (Sven: 100 % bei 3,80 V nach 14 h). Jetzt alles nach Uhrzeit, und die Oberfläche
    // ruft batteryTick() alle 5 s auf.
    static float avg = -1;
    static uint32_t lastMs = 0;
    const uint32_t now = millis();
    // Unter Last (GPS sucht, Funk sendet) sackt die Spannung kurz ab; im flachen Teil der Kennlinie sind das schnell
    // 5–10 %. Darum zählt der höchste Wert der letzten 10 Minuten (obere Hüllkurve), nicht jeder Einzelwert.
    static int8_t slotMax[10];
    static uint32_t slotMin[10];
    static bool slotUsed[10];
    const uint32_t minute = now / 60000;
    if (usb) {
        for (bool &u : slotUsed)
            u = false;
    } else {
        const int k = minute % 10;
        if (!slotUsed[k] || slotMin[k] != minute) {
            slotUsed[k] = true;
            slotMin[k] = minute;
            slotMax[k] = (int8_t)pct;
        } else
            slotMax[k] = (int8_t)std::max<int>(slotMax[k], pct);
        int env = pct;
        for (int i = 0; i < 10; i++)
            if (slotUsed[i] && minute - slotMin[i] < 10)
                env = std::max<int>(env, slotMax[i]);
        pct = env;
    }
    if (avg < 0 || usb) {
        avg = pct;
    } else {
        const float dt = (float)(now - lastMs);
        avg += (pct - avg) * dt / (120000.0f + dt);
    }
    lastMs = now;
    const int target = (int)(avg + 0.5f);
    if (shown < 0 || usb) { // erster Wert oder am Ladekabel: direkt anzeigen
        shown = pct;
        stepMs = now | 1;
    } else if (target < shown) {
        // höchstens 1 % je 20 s nachziehen (nach einer Pause entsprechend mehr), nie steigen (ohne USB)
        const int steps = (int)((now - stepMs) / 20000);
        if (steps > 0) {
            shown = std::max(target, shown - steps);
            stepMs = now | 1;
        }
    } else
        stepMs = now | 1;
    return shown;
}

void batteryTick()
{
    static uint32_t last = 0;
    if (last && millis() - last < 5000)
        return;
    last = millis() | 1;
    batteryRate10(); // rechnet batteryPercent() mit
}

int batteryRate10()
{
    // Nach dem Abstecken fällt die Spannung erst schnell (Oberflächenladung): die ersten 15 min nicht mitzählen,
    // Wert erst nach 1 h Messung (bis 0.8.16: sofort ab Abstecken, nach 30 min – zeigte deutlich zu viel)
    static uint32_t unplugMs = 0, startMs = 0;
    static int startPct = -1;
    const int pct = batteryPercent();
    if (pct < 0 || !powerStatus || powerStatus->getHasUSB()) {
        unplugMs = startMs = 0;
        startPct = -1;
        return -1;
    }
    if (!unplugMs)
        unplugMs = millis() | 1;
    if (startPct < 0) {
        // Ab 0.8.28 zusätzlich erst unter 4,05 V: direkt nach dem Vollladen fällt die Spannung oben schnell (steiler Teil
        // der Kennlinie, Prozent aus Spannung) – Sven sah so 9,2 %/h statt ~3,5 %/h. Spätestens nach 90 min wird gemessen.
        const uint32_t since = millis() - unplugMs;
        if (since < 15 * 60 * 1000UL || (since < 90 * 60 * 1000UL && powerStatus->getBatteryVoltageMv() > 4050))
            return -1;
        startPct = pct;
        startMs = millis() | 1;
        return -1;
    }
    const uint32_t el = millis() - startMs;
    if (el < 60 * 60 * 1000UL)
        return -1;
    return (int)((uint64_t)std::max(0, startPct - pct) * 36000000ULL / el); // 0,1 % pro Stunde
}

static uint32_t gpsIntervalBase(uint32_t configuredMs);
// Automatik, GPS in Ruhe (Einstellung gpsRest). „Immer an“ = Takt unter 10 s: der Empfänger schläft nie.
uint32_t gpsRestMs(uint8_t r)
{
    static const uint32_t MS[] = {2 * 60 * 1000, 5 * 60 * 1000, 15 * 60 * 1000, 5 * 1000};
    return MS[r % 4];
}
const char *gpsRestName(uint8_t r)
{
    static const char *const N[] = {"alle 2 min", "alle 5 min", "alle 15 min", "immer an"};
    return N[r % 4];
}
// Live-Standort an: GPS mindestens so oft wie gesendet wird
uint32_t gpsIntervalMs(uint32_t configuredMs)
{
    uint32_t ms = gpsIntervalBase(configuredMs);
    if (liveActive() && liveIntervalMs() < ms)
        ms = liveIntervalMs();
    return ms;
}

static uint32_t gpsIntervalBase(uint32_t configuredMs)
{
    if (gpsTrackOnly()) {
        state = "Track: GPS alle 10 s";
        return GPS_TRACK_MS;
    }
    if (gpsFast()) {
        state = "Navigation/Kompass/Karte: GPS alle 2 s";
        return GPS_FAST_MS;
    }
    if (settings().profile != PROF_AUTO || config.position.gps_update_interval != PROFILES[PROF_AUTO].gpsEvery)
        return configuredMs;
    const uint8_t r = settings().gpsRest % 4;
    if (r == 3) { // „immer an“ gilt auch beim Laden und Bedienen (nur bei fast leerem Akku nicht)
        if (!(powerStatus && powerStatus->getHasBattery() && !powerStatus->getHasUSB() && powerStatus->getBatteryChargePercent() <= 15)) {
            state = "Ruhe: GPS immer an";
            return gpsRestMs(r);
        }
    }
    if (powerStatus && powerStatus->getIsCharging()) {
        state = "Lädt: GPS alle 30 s";
        return 30 * 1000;
    }
    if (powerStatus && powerStatus->getHasBattery() && powerStatus->getBatteryChargePercent() <= 15) {
        state = "Akku fast leer: GPS alle 30 min";
        return 30 * 60 * 1000;
    }
    if (lastActive && millis() - lastActive < 5 * 60 * 1000) {
        state = "Bedienen: GPS alle 2 min";
        return 2 * 60 * 1000;
    }
    static const char *const REST_TEXT[] = {"Ruhe: GPS alle 2 min", "Ruhe: GPS alle 5 min", "Ruhe: GPS alle 15 min", "Ruhe: GPS immer an"};
    state = REST_TEXT[r];
    return gpsRestMs(r);
}

const char *autoState()
{
    return state;
}
} // namespace ThinkKira
#endif
