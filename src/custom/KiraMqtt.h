// ThinkKira – MQTT-Auswahl: was das Gerät an den MQTT-Server sendet und was es von dort übernimmt.
// Datei ist in ThinkKiraM5, ThinkKiraSX und ThinkKiraGAT gleich. Einstellung „mqttmask“, Befehl mqtt|maske.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mesh/generated/meshtastic/mesh.pb.h"
#include <stdint.h>

namespace ThinkKira
{

enum MqttBit : uint16_t {
    MQTT_TX_POSITION = 1 << 0,  // Standort, Wegpunkte
    MQTT_TX_TELEMETRY = 1 << 1, // Akku und Gerätewerte
    MQTT_TX_NODEINFO = 1 << 2,  // Name und Gerätetyp
    MQTT_TX_TEXT = 1 << 3,      // Nachrichten und alles Übrige
    MQTT_TX_OTHERS = 1 << 4,    // auch Daten anderer Geräte aus dem Funknetz
    MQTT_RX_TEXT = 1 << 5,      // Nachrichten und alles Übrige
    MQTT_RX_POSITION = 1 << 6,  // Standorte, Wegpunkte und Gerätewerte anderer Geräte
    MQTT_RX_RELAY = 1 << 7,     // Geholtes ins Funknetz weitergeben
    MQTT_RX_TIME = 1 << 8,      // Uhrzeit (WLAN bzw. Programm/App)
};
constexpr uint16_t MQTT_ALL = 0x1ff;

uint16_t mqttMask(); // KiraSettings.cpp

inline bool mqttHas(uint16_t bit)
{
    return mqttMask() & bit;
}

// Darf dieses Paket zum Server? decoded: entschlüsselte Fassung (nicht lesbare fremde Pakete zählen als Nachricht)
inline bool mqttMaySend(const meshtastic_MeshPacket &decoded, bool own)
{
    if (!own && !mqttHas(MQTT_TX_OTHERS))
        return false;
    if (decoded.which_payload_variant != meshtastic_MeshPacket_decoded_tag)
        return mqttHas(MQTT_TX_TEXT);
    switch (decoded.decoded.portnum) {
    case meshtastic_PortNum_POSITION_APP:
    case meshtastic_PortNum_WAYPOINT_APP:
        return mqttHas(MQTT_TX_POSITION);
    case meshtastic_PortNum_TELEMETRY_APP:
        return mqttHas(MQTT_TX_TELEMETRY);
    case meshtastic_PortNum_NODEINFO_APP:
        return mqttHas(MQTT_TX_NODEINFO);
    default:
        return mqttHas(MQTT_TX_TEXT);
    }
}

// Kam das Paket direkt vom MQTT-Server? (via_mqtt allein gilt auch für Pakete, die ein anderes Gerät gefunkt hat)
inline bool mqttFromServer(const meshtastic_MeshPacket &p)
{
    return p.transport_mechanism == meshtastic_MeshPacket_TransportMechanism_TRANSPORT_MQTT;
}

inline bool mqttTakesAll()
{
    return mqttHas(MQTT_RX_TEXT) && mqttHas(MQTT_RX_POSITION);
}

// Paket vom Server übernehmen? Nicht lesbare zählen als Nachricht. Namen und Empfangsbestätigungen immer, sonst fehlen Absender und Schlüssel
inline bool mqttMayReceive(const meshtastic_MeshPacket &p)
{
    if (p.which_payload_variant != meshtastic_MeshPacket_decoded_tag)
        return mqttHas(MQTT_RX_TEXT);
    switch (p.decoded.portnum) {
    case meshtastic_PortNum_NODEINFO_APP:
    case meshtastic_PortNum_ROUTING_APP:
        return true;
    case meshtastic_PortNum_POSITION_APP:
    case meshtastic_PortNum_WAYPOINT_APP:
    case meshtastic_PortNum_TELEMETRY_APP:
        return mqttHas(MQTT_RX_POSITION);
    default:
        return mqttHas(MQTT_RX_TEXT);
    }
}

inline bool mqttMayRelay(const meshtastic_MeshPacket &p)
{
    return !mqttFromServer(p) || mqttHas(MQTT_RX_RELAY);
}

} // namespace ThinkKira
