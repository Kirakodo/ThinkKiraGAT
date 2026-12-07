// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && !HAS_SCREEN && defined(PIN_QSPI_SCK)
#include "KiraMap.h"
#include <Arduino.h>
#include <nrf.h>
#include <algorithm>
#include <string.h>

namespace ThinkKira
{

// ---------- QSPI-Flash (Register direkt, einfache Lese-/Schreibbefehle: kein Quad-Modus nötig) ----------
namespace
{
constexpr uint32_t META = 0;      // Sektor mit Kennung + Größe
constexpr uint32_t DATA = 4096;   // Kartendatei ab hier
constexpr uint32_t MAGIC = 0x50414d4b; // "KMAP"
constexpr uint32_t TRACK_AREA = 128 * 1024; // am Ende des Chips
constexpr uint32_t SLOT = 24 * 1024, SLOTS = 5, REC = 16, THDR = 16;
constexpr uint32_t TMAGIC = 0x4b52544b; // "KTRK"
int depth = 0;                    // verschachtelte open()
uint32_t chip = 0, chipBytes = 0; // JEDEC-ID, Größe
bool probed = false;
alignas(4) uint8_t page[256];     // Puffer für eine Flash-Seite (Schreiben)
uint32_t pageFill = 0;

bool waitReady(uint32_t ms)
{
    uint32_t t0 = millis();
    while (!NRF_QSPI->EVENTS_READY)
        if (millis() - t0 > ms)
            return false;
    NRF_QSPI->EVENTS_READY = 0;
    return true;
}
// eigener Befehl: opcode + bis zu 8 Byte; Antwortbytes landen in CINSTRDAT0/1
bool cinstr(uint8_t op, uint8_t len, uint32_t dat0 = 0)
{
    NRF_QSPI->CINSTRDAT0 = dat0;
    NRF_QSPI->EVENTS_READY = 0;
    NRF_QSPI->CINSTRCONF = op | ((uint32_t)len << 8) | (1u << 12) | (1u << 13); // IO2/IO3 hoch (WP#/HOLD#)
    return waitReady(50);
}
bool waitIdle(uint32_t ms) // WIP-Bit im Statusregister
{
    uint32_t t0 = millis();
    do {
        if (!cinstr(0x05, 2))
            return false;
        if (!(NRF_QSPI->CINSTRDAT0 & 1))
            return true;
        delay(1);
    } while (millis() - t0 < ms);
    return false;
}

bool open()
{
    if (depth++)
        return true;
    NRF_QSPI->PSEL.SCK = PIN_QSPI_SCK;
    NRF_QSPI->PSEL.CSN = PIN_QSPI_CS;
    NRF_QSPI->PSEL.IO0 = PIN_QSPI_IO0;
    NRF_QSPI->PSEL.IO1 = PIN_QSPI_IO1;
    NRF_QSPI->PSEL.IO2 = PIN_QSPI_IO2;
    NRF_QSPI->PSEL.IO3 = PIN_QSPI_IO3;
    NRF_QSPI->IFCONFIG0 = 0;                     // FASTREAD, PP, 24-Bit-Adressen, 256-Byte-Seiten
    NRF_QSPI->IFCONFIG1 = (1u << 28) | 1;        // 16 MHz, SPI-Modus 0
    NRF_QSPI->ENABLE = 1;
    NRF_QSPI->EVENTS_READY = 0;
    NRF_QSPI->TASKS_ACTIVATE = 1;
    if (!waitReady(50))
        return false;
    cinstr(0xAB, 1); // aus dem Tiefschlaf holen
    delayMicroseconds(50);
    return true;
}
void close()
{
    if (depth <= 0 || --depth)
        return;
    cinstr(0xB9, 1); // Tiefschlaf (spart Strom)
    NRF_QSPI->TASKS_DEACTIVATE = 1;
    delayMicroseconds(10);
    NRF_QSPI->ENABLE = 0;
    // nRF52840 Anomalie 122: sonst bleibt Strom im abgeschalteten QSPI
    *(volatile uint32_t *)0x40029010ul = 1;
    *(volatile uint32_t *)0x40029054ul = 1;
}
struct Session {
    bool ok;
    Session() : ok(open()) {}
    ~Session() { close(); }
};

void probe()
{
    if (probed)
        return;
    probed = true;
#ifdef THINKKIRA_GAT_NO_QSPI
    return; // kein Speicher-Chip: die QSPI-Pins sind beim GAT562 30S das Steuerkreuz (26/28/30)
#endif
    Session s;
    if (!s.ok || !cinstr(0x9F, 4))
        return;
    chip = NRF_QSPI->CINSTRDAT0 & 0xFFFFFF;
    uint8_t cap = (chip >> 16) & 0xFF;
    if (chip == 0 || chip == 0xFFFFFF || cap < 0x10 || cap > 0x19)
        chip = 0;
    else
        chipBytes = 1u << cap;
}

// beliebige Adresse/Länge lesen (QSPI-DMA braucht 4-Byte-Ausrichtung)
bool readAt(uint32_t addr, uint8_t *dst, uint32_t len)
{
    alignas(4) static uint8_t buf[256];
    while (len) {
        uint32_t a = addr & ~3u, skip = addr - a;
        uint32_t n = std::min<uint32_t>(len, sizeof(buf) - skip);
        uint32_t cnt = (skip + n + 3) & ~3u;
        NRF_QSPI->READ.SRC = a;
        NRF_QSPI->READ.DST = (uint32_t)buf;
        NRF_QSPI->READ.CNT = cnt;
        NRF_QSPI->EVENTS_READY = 0;
        NRF_QSPI->TASKS_READSTART = 1;
        if (!waitReady(100))
            return false;
        memcpy(dst, buf + skip, n);
        addr += n;
        dst += n;
        len -= n;
    }
    return true;
}
bool erase4k(uint32_t addr)
{
    NRF_QSPI->ERASE.PTR = addr;
    NRF_QSPI->ERASE.LEN = 0; // 4 KB
    NRF_QSPI->EVENTS_READY = 0;
    NRF_QSPI->TASKS_ERASESTART = 1;
    return waitReady(500) && waitIdle(500);
}
bool program(uint32_t addr, const uint8_t *src, uint32_t len) // len Vielfaches von 4, innerhalb einer Seite
{
    NRF_QSPI->WRITE.DST = addr;
    NRF_QSPI->WRITE.SRC = (uint32_t)src;
    NRF_QSPI->WRITE.CNT = len;
    NRF_QSPI->EVENTS_READY = 0;
    NRF_QSPI->TASKS_WRITESTART = 1;
    return waitReady(100) && waitIdle(100);
}
// gesammelte Seite schreiben; vorher den Sektor löschen, wenn die Seite einen neuen beginnt
bool flushPage(uint32_t pageAddr)
{
    if (!pageFill)
        return true;
    if (pageAddr % 4096 == 0 && !erase4k(pageAddr))
        return false;
    uint32_t n = (pageFill + 3) & ~3u;
    memset(page + pageFill, 0xFF, n - pageFill);
    bool ok = program(pageAddr, page, n);
    pageFill = 0;
    return ok;
}

uint32_t u32(const uint8_t *b)
{
    return b[0] | (b[1] << 8) | (b[2] << 16) | ((uint32_t)b[3] << 24);
}
int b64val(char c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+' || c == '-')
        return 62;
    if (c == '/' || c == '_')
        return 63;
    return -1;
}
} // namespace

KiraMapFile &mapFile()
{
    static KiraMapFile m;
    return m;
}

uint32_t KiraMapFile::storageBytes()
{
    probe();
    return chipBytes > TRACK_AREA * 2 ? chipBytes - TRACK_AREA : chipBytes;
}
void KiraMapFile::hold()
{
    if (storageBytes())
        open();
}
void KiraMapFile::release()
{
    if (chipBytes)
        close();
}
uint32_t KiraMapFile::chipId()
{
    probe();
    return chip;
}

bool KiraMapFile::available()
{
    if (checked)
        return ok;
    checked = true;
    ok = false;
    if (!storageBytes())
        return false;
    Session s;
    uint8_t m[8], h[32];
    if (!s.ok || !readAt(META, m, 8) || u32(m) != MAGIC)
        return false;
    size = u32(m + 4);
    if (size < 32 || size > chipBytes - DATA || !readAt(DATA, h, 32) || memcmp(h, "TKM1", 4))
        return false;
    hdr.version = h[4] | (h[5] << 8);
    hdr.level = h[6] | (h[7] << 8);
    hdr.latMin = (int32_t)u32(h + 8);
    hdr.lonMin = (int32_t)u32(h + 12);
    hdr.latMax = (int32_t)u32(h + 16);
    hdr.lonMax = (int32_t)u32(h + 20);
    hdr.nx = h[24] | (h[25] << 8);
    hdr.ny = h[26] | (h[27] << 8);
    ok = hdr.version == 1 && hdr.nx && hdr.ny && size >= 32 + 8u * hdr.nx * hdr.ny;
    return ok;
}

bool KiraMapFile::readTile(int tx, int ty, std::vector<uint8_t> &out)
{
    out.clear();
    if (!available() || tx < 0 || ty < 0 || tx >= hdr.nx || ty >= hdr.ny)
        return false;
    Session s;
    uint8_t ix[8];
    if (!s.ok || !readAt(DATA + 32 + 8u * (ty * hdr.nx + tx), ix, 8))
        return false;
    uint32_t off = u32(ix), len = u32(ix + 4);
    if (!len || len > 16 * 1024 || off + len > size)
        return false;
    out.resize(len);
    if (!readAt(DATA + off, out.data(), len)) {
        out.clear();
        return false;
    }
    return true;
}

bool KiraMapFile::beginUpload(uint32_t bytes, std::string &error)
{
    if (!storageBytes()) {
        error = "Kein Kartenspeicher im Gerät gefunden";
        return false;
    }
    uint32_t room = storageBytes() - DATA;
    if (bytes < 40 || bytes > room) {
        error = "Karte zu groß (" + std::to_string(bytes / 1024) + " KB, Platz " + std::to_string(room / 1024) + " KB)";
        return false;
    }
    Session s;
    if (!s.ok || !erase4k(META)) { // alte Karte ungültig machen
        error = "Kartenspeicher antwortet nicht";
        return false;
    }
    checked = false;
    rev++;
    upExpected = bytes;
    upBytes = 0;
    pageFill = 0;
    uploading = true;
    return true;
}

bool KiraMapFile::appendBase64(const char *b64)
{
    if (!uploading)
        return false;
    Session s;
    if (!s.ok)
        return false;
    uint32_t acc = 0;
    int bits = 0;
    for (const char *c = b64; *c && *c != '='; c++) {
        int v = b64val(*c);
        if (v < 0)
            return false;
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (upBytes >= upExpected)
                return false;
            page[pageFill++] = (acc >> bits) & 0xFF;
            upBytes++;
            if (pageFill == sizeof(page) && !flushPage(DATA + upBytes - sizeof(page)))
                return false;
        }
    }
    return true;
}

bool KiraMapFile::finishUpload(std::string &error)
{
    if (!uploading) {
        error = "kein Upload aktiv";
        return false;
    }
    uploading = false;
    {
        Session s;
        if (!s.ok || !flushPage(DATA + upBytes - pageFill)) {
            error = "Schreiben fehlgeschlagen";
            return false;
        }
        if (upBytes != upExpected) {
            error = "unvollständig (" + std::to_string(upBytes) + " von " + std::to_string(upExpected) + " Byte)";
            return false;
        }
        alignas(4) static uint8_t m[8];
        uint32_t v[2] = {MAGIC, upBytes};
        memcpy(m, v, 8);
        if (!program(META, m, 8)) {
            error = "Schreiben fehlgeschlagen";
            return false;
        }
    }
    checked = false;
    rev++;
    if (!available()) {
        error = "Datei ist keine gültige ThinkKira-Karte";
        return false;
    }
    return true;
}

bool KiraMapFile::remove()
{
    {
        Session s;
        if (s.ok && storageBytes())
            erase4k(META);
    }
    uploading = false;
    checked = false;
    rev++;
    return true;
}

// ---------- Tracks im internen Flash (der GAT562 hat keinen QSPI-Chip) ----------
// Bereich TRK_BASE..0xEA000 (darüber WarmNodeStore + LittleFS). Das Linker-Skript der Variante endet bei TRK_BASE,
// die Firmware kann den Bereich also nie überdecken. Bootloader schreibt nur so weit wie die neue Firmware: Tracks
// bleiben bei Updates erhalten. Punkte werden im RAM gesammelt und alle TBUF Punkte geschrieben (schont den Flash).
} // namespace ThinkKira
#include "flash/flash_nrf5x.h"
namespace ThinkKira
{
namespace
{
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
