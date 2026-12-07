// ThinkKira GAT – die letzten Textnachrichten für die eigene Oberfläche + Senden (wie ThinkKiraM5).
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mesh/SinglePortModule.h"
#include <stdint.h>

namespace ThinkKira
{

struct KiraMessage {
    uint32_t from = 0; // Absender (eigene Nummer bei gesendeten)
    uint32_t to = 0;   // Empfänger (Broadcast oder Knoten)
    uint8_t channel = 0;
    uint32_t rxTime = 0; // Unix-Zeit, 0 = unbekannt
    uint32_t atMs = 0;
    bool outgoing = false;
    char text[200] = {0};
};

constexpr int MSG_MAX = 20;

class KiraMessageModule : public SinglePortModule
{
  public:
    KiraMessageModule();
    int count() const { return n; }
    const KiraMessage &get(int i) const; // 0 = neueste
    int unread() const { return unreadCount; }
    void markRead() { unreadCount = 0; }
    uint32_t lastInMs() const { return lastIn; }
    bool send(const char *text, uint32_t to, uint8_t channel = 0);

    // Empfangenes SOS eines anderen Geräts (SOS-Text wie ThinkKiraM5: "... (https://osm.org/?mlat=..&mlon=..)")
    struct Sos {
        uint32_t from = 0;
        int32_t lat = 0, lon = 0;
        uint32_t atMs = 0;
        bool active = false;
        uint16_t starts = 0; // zählt neue SOS
    };
    const Sos &sos() const { return sosIn; }

  protected:
    ProcessMessage handleReceived(const meshtastic_MeshPacket &mp) override;

  private:
    void add(const KiraMessage &m);
    void checkSos(const meshtastic_MeshPacket &mp);
    Sos sosIn;
    KiraMessage ring[MSG_MAX];
    int head = 0, n = 0, unreadCount = 0;
    uint32_t lastIn = 0;
};

extern KiraMessageModule *kiraMessages;

} // namespace ThinkKira
