// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA
#include "KiraMessages.h"
#include "KiraLed.h"
#include "KiraSettings.h"
#include "MeshService.h"
#include "NodeDB.h"
#include "RTC.h"
#include "configuration.h"
#include "main.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace ThinkKira
{

KiraMessageModule *kiraMessages = nullptr;


KiraMessageModule::KiraMessageModule() : SinglePortModule("kiramsg", meshtastic_PortNum_TEXT_MESSAGE_APP)
{
    isPromiscuous = false;
}

const KiraMessage &KiraMessageModule::get(int i) const
{
    return ring[(head - 1 - i + MSG_MAX * 2) % MSG_MAX];
}

void KiraMessageModule::add(const KiraMessage &m)
{
    ring[head] = m;
    head = (head + 1) % MSG_MAX;
    if (n < MSG_MAX)
        n++;
}

void KiraMessageModule::clear()
{
    head = n = unreadCount = 0;
}

ProcessMessage KiraMessageModule::handleReceived(const meshtastic_MeshPacket &mp)
{
    if (isFromUs(&mp))
        return ProcessMessage::CONTINUE;
    KiraMessage m;
    m.from = mp.from;
    m.to = mp.to;
    m.channel = mp.channel;
    m.rxTime = mp.rx_time ? mp.rx_time : getValidTime(RTCQualityDevice);
    m.atMs = millis();
    size_t len = mp.decoded.payload.size < sizeof(m.text) - 1 ? mp.decoded.payload.size : sizeof(m.text) - 1;
    memcpy(m.text, mp.decoded.payload.bytes, len);
    m.text[len] = 0;
    add(m);
    unreadCount++;
    checkSos(mp);
    ledEvent(LED_MSG);
    return ProcessMessage::CONTINUE; // andere Module (Meshtastic, App) bekommen die Nachricht auch
}

// ThinkKira-SOS: "<Text> bei 52.40000, 13.00000 (https://osm.org/?mlat=52.40000&mlon=13.00000)" bzw. "<Text> - Position
// unbekannt (kein GPS)"; Ende: "SOS beendet - alles in Ordnung."
void KiraMessageModule::checkSos(const meshtastic_MeshPacket &mp)
{
    char t[sizeof(mp.decoded.payload.bytes) + 1];
    memcpy(t, mp.decoded.payload.bytes, mp.decoded.payload.size);
    t[mp.decoded.payload.size] = 0;
    if (!strncmp(t, "SOS beendet", 11)) {
        if (sosIn.from == mp.from)
            sosIn.active = false;
        return;
    }
    const char *u = strstr(t, " (https://osm.org/?mlat=");
    bool noGps = !u && strstr(t, " - Position unbekannt (kein GPS)");
    if (!u && !noGps)
        return;
    if (sosIn.from != mp.from || !sosIn.active) {
        sosIn = Sos{mp.from, 0, 0, 0, true, (uint16_t)(sosIn.starts + 1)};
    }
    sosIn.atMs = millis();
    if (u) {
        const char *lo = strstr(u, "&mlon=");
        double la = atof(u + 24), ln = lo ? atof(lo + 6) : 0;
        if (lo && (la || ln) && la >= -90 && la <= 90 && ln >= -180 && ln <= 180) {
            sosIn.lat = (int32_t)lround(la * 1e7);
            sosIn.lon = (int32_t)lround(ln * 1e7);
        }
    }
}

bool KiraMessageModule::send(const char *text, uint32_t to, uint8_t channel)
{
    meshtastic_MeshPacket *p = allocDataPacket();
    if (!p)
        return false;
    p->to = to;
    p->channel = channel;
    p->want_ack = to != NODENUM_BROADCAST;
    size_t len = strlen(text);
    if (len > sizeof(p->decoded.payload.bytes))
        len = sizeof(p->decoded.payload.bytes);
    memcpy(p->decoded.payload.bytes, text, len);
    p->decoded.payload.size = len;
    service->sendToMesh(p, RX_SRC_LOCAL, true); // auch an die App
    KiraMessage m;
    m.from = nodeDB->getNodeNum();
    m.to = to;
    m.channel = channel;
    m.rxTime = getValidTime(RTCQualityDevice);
    m.atMs = millis();
    m.outgoing = true;
    strncpy(m.text, text, sizeof(m.text) - 1);
    add(m);
    return true;
}

} // namespace ThinkKira
#endif
