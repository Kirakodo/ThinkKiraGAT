// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && !HAS_SCREEN
#include "KiraTrack.h"
#include "flash/flash_nrf5x.h"
#include <algorithm>
#include <string.h>

namespace ThinkKira
{

// ---------- Tracks im internen Flash (der GAT562 hat keinen QSPI-Chip) ----------
// Bereich TRK_BASE..0xEA000 (darüber WarmNodeStore + LittleFS). Das Linker-Skript der Variante endet bei TRK_BASE,
// die Firmware kann den Bereich also nie überdecken. Bootloader schreibt nur so weit wie die neue Firmware: Tracks
// bleiben bei Updates erhalten. Punkte werden im RAM gesammelt und alle TBUF Punkte geschrieben (schont den Flash).
namespace
{
constexpr uint32_t SLOT = 24 * 1024, SLOTS = 5, REC = 16, THDR = 16;
constexpr uint32_t TMAGIC = 0x4b52544b; // "KTRK"
constexpr uint32_t TRK_BASE = 0xCC000; // = Ende FLASH im Linker-Skript thinkkira_gat562.ld
constexpr uint32_t TBUF = 16;
std::vector<TrackInfo> trks;
bool trksLoaded = false;
struct Pend {
    uint16_t id = 0;
    uint32_t n = 0;            // Punkte im Puffer
    uint32_t r[TBUF][4] = {};  // lat, lon, t, 0
} pend;

uint32_t slotAddr(uint8_t slot)
{
    return TRK_BASE + slot * SLOT;
}
TrackInfo *findTrack(uint16_t id)
{
    for (auto &t : trks)
        if (t.id == id)
            return &t;
    return nullptr;
}
bool recEmpty(uint8_t slot, uint32_t i)
{
    uint32_t r[4];
    flash_nrf5x_read(r, slotAddr(slot) + THDR + i * REC, REC);
    return r[3] == 0xFFFFFFFF;
}
uint32_t flashed(const TrackInfo &t) // schon im Flash
{
    return pend.n && pend.id == t.id ? t.points - pend.n : t.points;
}
void eraseSlot(uint8_t slot)
{
    flash_nrf5x_flush(); // Cache könnte diese Seite noch halten
    for (uint32_t a = 0; a < SLOT; a += 4096)
        flash_nrf5x_erase(slotAddr(slot) + a);
}
void loadTracks()
{
    if (trksLoaded)
        return;
    trksLoaded = true;
    trks.clear();
    for (uint8_t slot = 0; slot < SLOTS; slot++) {
        uint32_t h[4];
        flash_nrf5x_read(h, slotAddr(slot), THDR);
        if (h[0] != TMAGIC)
            continue;
        TrackInfo t;
        t.id = (uint16_t)h[1];
        t.start = h[2];
        t.slot = slot;
        uint32_t lo = 0, hi = TRACK_MAX_POINTS; // erster leerer Eintrag (nur hinten angehängt)
        while (lo < hi) {
            uint32_t mid = (lo + hi) / 2;
            if (recEmpty(slot, mid))
                hi = mid;
            else
                lo = mid + 1;
        }
        t.points = lo;
        trks.push_back(t);
    }
    std::sort(trks.begin(), trks.end(), [](const TrackInfo &a, const TrackInfo &b) { return a.id < b.id; });
}
} // namespace

void trackFlush()
{
    if (!pend.n)
        return;
    TrackInfo *t = findTrack(pend.id);
    if (t) {
        uint32_t first = t->points - pend.n;
        flash_nrf5x_write(slotAddr(t->slot) + THDR + first * REC, pend.r, pend.n * REC);
        flash_nrf5x_flush();
    }
    pend.n = 0;
}

bool trackStorageOk()
{
    return true;
}

const std::vector<TrackInfo> &trackList()
{
    loadTracks();
    return trks;
}

int trackNew(uint32_t start)
{
    loadTracks();
    trackFlush();
    bool used[SLOTS] = {false};
    for (auto &t : trks)
        used[t.slot] = true;
    int slot = -1;
    for (uint8_t i = 0; i < SLOTS && slot < 0; i++)
        if (!used[i])
            slot = i;
    if (slot < 0) { // alle belegt: ältesten Track überschreiben
        slot = trks.front().slot;
        trks.erase(trks.begin());
    }
    uint16_t id = 1;
    for (auto &t : trks)
        if (t.id >= id)
            id = t.id + 1;
    eraseSlot((uint8_t)slot);
    uint32_t h[4] = {TMAGIC, id, start, 0};
    flash_nrf5x_write(slotAddr(slot), h, THDR);
    flash_nrf5x_flush();
    TrackInfo t;
    t.id = id;
    t.start = start;
    t.slot = (uint8_t)slot;
    trks.push_back(t);
    return id;
}

bool trackAppend(uint16_t id, int32_t lat, int32_t lon, uint32_t tm)
{
    loadTracks();
    TrackInfo *t = findTrack(id);
    if (!t || t->points >= TRACK_MAX_POINTS)
        return false;
    if (pend.n && pend.id != id)
        trackFlush();
    pend.id = id;
    uint32_t *r = pend.r[pend.n++];
    r[0] = (uint32_t)lat;
    r[1] = (uint32_t)lon;
    r[2] = tm;
    r[3] = 0; // belegt
    t->points++;
    if (pend.n >= TBUF || t->points >= TRACK_MAX_POINTS)
        trackFlush();
    return true;
}

bool trackRead(uint16_t id, uint32_t idx, int32_t &lat, int32_t &lon, uint32_t &tm)
{
    loadTracks();
    TrackInfo *t = findTrack(id);
    if (!t || idx >= t->points)
        return false;
    uint32_t f = flashed(*t);
    uint32_t r[4];
    if (idx >= f)
        memcpy(r, pend.r[idx - f], REC);
    else
        flash_nrf5x_read(r, slotAddr(t->slot) + THDR + idx * REC, REC);
    lat = (int32_t)r[0];
    lon = (int32_t)r[1];
    tm = r[2];
    return true;
}

bool trackDelete(uint16_t id)
{
    loadTracks();
    TrackInfo *t = findTrack(id);
    if (!t)
        return false;
    if (pend.id == id)
        pend.n = 0;
    flash_nrf5x_flush();
    flash_nrf5x_erase(slotAddr(t->slot)); // Kopf weg = Platz frei
    trks.erase(trks.begin() + (t - trks.data()));
    return true;
}

void trackClearAll()
{
    loadTracks();
    while (!trks.empty())
        trackDelete(trks.front().id);
}

} // namespace ThinkKira
#endif
