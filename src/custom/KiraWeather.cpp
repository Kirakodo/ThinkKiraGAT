// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && !HAS_SCREEN
#include "KiraWeather.h"
#include "FSCommon.h"
#include "MeshService.h"
#include "NodeDB.h"
#include "SPILock.h"
#include "main.h"
#include "mesh/SinglePortModule.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace ThinkKira
{

static constexpr meshtastic_PortNum WX_PORT = (meshtastic_PortNum)288;
static constexpr uint32_t WX_EVERY_MS = 30 * 60 * 1000UL;
static const char *WX_PATH = "/kira/weather.txt";
static Weather wx;
static uint32_t askedMs = 0;

static void copyField(char *dst, size_t n, const char *s)
{
    strncpy(dst, s, n - 1);
    dst[n - 1] = 0;
}
static int16_t num(const char *s)
{
    return *s ? (int16_t)atoi(s) : WX_NONE;
}

static bool parse(const char *line, Weather &w)
{
    char b[240];
    copyField(b, sizeof(b), line);
    char *f[18] = {0};
    int n = 0;
    for (char *p = b; n < 18;) {
        f[n++] = p;
        char *e = strchr(p, '|');
        if (!e)
            break;
        *e = 0;
        p = e + 1;
    }
    if (n < 17 || strcmp(f[0], "W1"))
        return false;
    w = Weather();
    w.time = strtoul(f[1], nullptr, 10);
    copyField(w.place, sizeof(w.place), f[2]);
    w.temp = num(f[3]);
    w.feel = num(f[4]);
    copyField(w.desc, sizeof(w.desc), f[5]);
    w.wind = num(f[6]);
    w.gust = num(f[7]);
    w.hum = num(f[8]);
    w.tmin = num(f[9]);
    w.tmax = num(f[10]);
    w.risk = num(f[11]);
    copyField(w.rainMm, sizeof(w.rainMm), f[12]);
    copyField(w.rise, sizeof(w.rise), f[13]);
    copyField(w.set, sizeof(w.set), f[14]);
    copyField(w.rainText, sizeof(w.rainText), f[15]);
    copyField(w.bars, sizeof(w.bars), f[16]);
    w.valid = true;
    return true;
}

static void save(const char *line)
{
#ifdef FSCom
    concurrency::LockGuard g(spiLock);
    FSCom.mkdir("/kira");
    FSCom.remove(WX_PATH);
    File f = FSCom.open(WX_PATH, FILE_O_WRITE);
    if (!f)
        return;
    f.print(line);
    f.flush();
    f.close();
#endif
}

class KiraWeatherModule : public SinglePortModule
{
  public:
    KiraWeatherModule() : SinglePortModule("kirawx", WX_PORT) {}
    bool ask(int32_t lat, int32_t lon)
    {
        meshtastic_MeshPacket *p = allocDataPacket();
        if (!p)
            return false;
        p->to = NODENUM_BROADCAST;
        int len = snprintf((char *)p->decoded.payload.bytes, sizeof(p->decoded.payload.bytes), "WQ|%.3f|%.3f", lat * 1e-7, lon * 1e-7);
        p->decoded.payload.size = len;
        service->sendToMesh(p, RX_SRC_LOCAL, false);
        return true;
    }

  protected:
    ProcessMessage handleReceived(const meshtastic_MeshPacket &mp) override
    {
        if (isFromUs(&mp))
            return ProcessMessage::CONTINUE;
        if (mp.to != nodeDB->getNodeNum() && mp.to != NODENUM_BROADCAST)
            return ProcessMessage::CONTINUE;
        char t[sizeof(mp.decoded.payload.bytes) + 1];
        memcpy(t, mp.decoded.payload.bytes, mp.decoded.payload.size);
        t[mp.decoded.payload.size] = 0;
        if (!strncmp(t, "W1|", 3))
            weatherSet(t, mp.from);
        return ProcessMessage::STOP;
    }
};

static KiraWeatherModule *module = nullptr;

const Weather &weather()
{
    return wx;
}

bool weatherSet(const char *line, uint32_t from)
{
    Weather w;
    if (!parse(line, w))
        return false;
    w.atMs = millis();
    w.from = from;
    wx = w;
    save(line);
    return true;
}

bool weatherRequest()
{
    if (!module || !(localPosition.latitude_i || localPosition.longitude_i))
        return false;
    askedMs = millis();
    if (!askedMs)
        askedMs = 1;
    return module->ask(localPosition.latitude_i, localPosition.longitude_i);
}

uint32_t weatherAskedMs()
{
    return askedMs;
}

void weatherTick()
{
    uint32_t now = millis();
    if (now < 2 * 60 * 1000UL) // erst nach dem Start (GPS, Funk) fragen
        return;
    bool fresh = wx.valid && wx.atMs && now - wx.atMs < WX_EVERY_MS;
    if (!fresh && (!askedMs || now - askedMs > WX_EVERY_MS))
        weatherRequest();
}

void weatherBegin()
{
    if (!module)
        module = new KiraWeatherModule();
#ifdef FSCom
    char line[240] = {0};
    {
        concurrency::LockGuard g(spiLock);
        File f = FSCom.open(WX_PATH, FILE_O_READ);
        if (f) {
            size_t n = f.read((uint8_t *)line, sizeof(line) - 1);
            line[n] = 0;
            f.close();
        }
    }
    Weather w;
    if (line[0] && parse(line, w))
        wx = w; // atMs = 0: gilt als alt, wird neu angefragt
#endif
}

} // namespace ThinkKira
#endif
