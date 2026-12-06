// ThinkKira – Befehlskanal auf eigenem Port 287 (Text, Felder mit "|" getrennt).
//
// Vom angeschlossenen Client (Konfigurator über USB/Bluetooth):
//   "wifiscan"          -> je Netz "w|<rssi>|<offen 0/1>|<ssid>", danach "w|end|<anzahl>"
//   "get"               -> "m|<meshtastic|kira>|<version>"
//   "info"              -> "i|version|gps v1/v2|flashKB|flashBuildKB|appKB|appSlotKB|fsUsedKB|psramEfuseMB|psramKB|heapKB|akku%|mV|usb"
//                          und "f|fsTotalKB"
//   "mode|<meshtastic|kira>" -> "m|…", danach Neustart (nur bei Änderung)
//   "stats"             -> "s|rxGut|rxFehler|tx|weitergeleitet|pings|pongs",
//                          je gehörtem Paket "h|<von hex>|<rssi>|<snr>|<vor s>",
//                          je Reichweitentest "r|<nr>|<von hex>|<rssi dort>|<snr dort>|<rssi hier>|<snr hier>|<vor s>", "s|end"
//   "ping"              -> sendet Ping an direkte Nachbarn, Antwort kommt als "r|…"
// Über Funk (nur zwischen ThinkKira-Geräten, direkte Nachbarn, hop_limit 0):
//   "ping|<nr>"  -> Antwort "pong|<nr>|<rssi>|<snr>" an den Absender
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <string>
#include "custom/features.h"
#include "mesh/SinglePortModule.h"

namespace ThinkKira
{
constexpr meshtastic_PortNum KIRA_PORTNUM = (meshtastic_PortNum)287;

class KiraModule : public SinglePortModule
{
  public:
    KiraModule() : SinglePortModule("thinkkira", KIRA_PORTNUM) {}
    bool sendPing(); // auch von Konsole/Bildschirm nutzbar
    void replyNow(const char *text); // sofort, bei voller Warteschlange zum Handy über die Ausgangs-Warteschlange
    bool sendRaw(const char *text);  // direkt in die Warteschlange zum Handy (nur KiraOutbox/replyNow)
    // Diagnose (im Konfigurator-Fehlerprotokoll): Befehle empfangen, Antworten verzögert/verloren
    uint32_t statCmds = 0, statDeferred = 0, statDropped = 0;

  protected:
    ProcessMessage handleReceived(const meshtastic_MeshPacket &mp) override;

  private:
    void handleLocal(char *cmd);
    void handleRemote(const meshtastic_MeshPacket &mp, char *cmd);
    void reply(const char *text);
    void sendRadio(uint32_t to, const char *text);
    void wifiScan();
    void sendStats();
    void sendMode();
    void sendSos();
    void sendAlarms();
    void sendSaver();
    void sendInfo();
    void sendUi();
    void sendMenu();
    void sendTips();
    void sendWaypoints();
    void waypointCommand(char *cmd);
    void sendTrack(int id = -1);
    void sendTrackList();
    void mapCommand(char *cmd);
    std::string menuUpload; // Designer-Menü wird in Stücken übertragen
    std::string tipsUpload; // eigene Start-Tipps, ebenso
    uint32_t lastPongMs = 0;
    bool pingFromClient = false;
};

extern KiraModule *kiraModule;
void setupModule();
void renameDefaultOwner(); // „Meshtastic abcd“ → „ThinkKira abcd“
} // namespace ThinkKira
