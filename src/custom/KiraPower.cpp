// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && !HAS_SCREEN
#include "KiraPower.h"
#include "KiraSettings.h"
#include "NodeDB.h"

namespace ThinkKira
{
using GpsMode = meshtastic_Config_PositionConfig_GpsMode;

struct ProfileDef {
    const char *de, *en;
    GpsMode gps;
    uint32_t gpsEvery, sendEvery; // Sekunden
    bool bluetooth;
};

static const ProfileDef PROFILES[PROF_COUNT] = {
    {"Wandern", "Hiking", meshtastic_Config_PositionConfig_GpsMode_ENABLED, 30, 900, true},
    {"Basis", "Basic", meshtastic_Config_PositionConfig_GpsMode_ENABLED, 300, 1800, true},
    {"Nur Nachrichten", "Messages only", meshtastic_Config_PositionConfig_GpsMode_DISABLED, 0, 3600, true},
    {"Maximal sparen", "Max. saving", meshtastic_Config_PositionConfig_GpsMode_DISABLED, 0, 3600, false},
};

const char *profileName(uint8_t p)
{
    bool en = settings().lang;
    if (p < PROF_COUNT)
        return en ? PROFILES[p].en : PROFILES[p].de;
    return en ? "Custom" : "Eigene";
}

static bool matches(const ProfileDef &d)
{
    const auto &pos = config.position;
    return pos.gps_mode == d.gps && (d.gps != meshtastic_Config_PositionConfig_GpsMode_ENABLED || pos.gps_update_interval == d.gpsEvery) &&
           pos.position_broadcast_secs == d.sendEvery && config.bluetooth.enabled == d.bluetooth;
}

uint8_t currentProfile()
{
    uint8_t p = settings().profile;
    return p < PROF_COUNT && matches(PROFILES[p]) ? p : PROF_CUSTOM;
}

bool applyProfile(uint8_t p)
{
    if (p >= PROF_COUNT)
        return false;
    const ProfileDef &d = PROFILES[p];
    bool reboot = config.bluetooth.enabled != d.bluetooth || config.position.gps_mode != d.gps;
    config.position.gps_mode = d.gps;
    if (d.gpsEvery)
        config.position.gps_update_interval = d.gpsEvery;
    config.position.position_broadcast_secs = d.sendEvery;
    config.position.position_broadcast_smart_enabled = true;
    config.bluetooth.enabled = d.bluetooth;
    nodeDB->saveToDisk(SEGMENT_CONFIG);
    settings().profile = p;
    saveSettings();
    return reboot;
}

} // namespace ThinkKira
#endif
