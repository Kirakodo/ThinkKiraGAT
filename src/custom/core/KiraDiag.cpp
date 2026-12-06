// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA
#include "KiraDiag.h"
#include "FSCommon.h"
#include "SPILock.h"
#include "configuration.h"
#include "custom/features.h"
#include <string.h>
#ifdef ARCH_ESP32
#include <esp_attr.h>
#include <esp_system.h>
#endif

namespace ThinkKira
{
namespace
{
constexpr uint32_t MAGIC = 0x4B495241; // "KIRA"
constexpr const char *PATH = "/kira/boots.txt";
constexpr size_t KEEP = 12;

struct Diag {
    uint32_t magic;
    uint32_t upSec;      // Laufzeit beim letzten Lebenszeichen
    uint32_t minHeapKB;  // kleinster gesehener freier Speicher
    uint32_t threadAt;   // millis() beim Start des laufenden Ablaufs
    char thread[20];     // laufender Ablauf ("" = Hauptschleife wartet)
    char crumb[24];      // letzter Merkpunkt
    uint32_t check;
};

#ifdef ARCH_ESP32
RTC_NOINIT_ATTR Diag rtc;
#else
Diag rtc;
#endif

uint32_t sum(const Diag &d)
{
    uint32_t s = d.magic ^ 0x5A5A5A5A;
    const uint8_t *p = (const uint8_t *)&d;
    for (size_t i = 0; i < offsetof(Diag, check); i++)
        s = s * 31 + p[i];
    return s;
}

// Beim Start (vor setup) den alten Stand sichern und neu beginnen
struct Snapshot {
    Diag prev;
    bool valid;
    Snapshot()
    {
        valid = rtc.magic == MAGIC && rtc.check == sum(rtc);
        prev = rtc;
        prev.thread[sizeof(prev.thread) - 1] = 0;
        prev.crumb[sizeof(prev.crumb) - 1] = 0;
        memset(&rtc, 0, sizeof(rtc));
        rtc.magic = MAGIC;
        rtc.minHeapKB = UINT32_MAX;
        rtc.check = sum(rtc);
    }
} snap;

std::string reasonText()
{
#ifdef ARCH_ESP32
    static const char *const R[] = {"unbekannt", "Einschalten",      "extern",   "Software", "Absturz",       "Watchdog (Interrupt)",
                                    "Watchdog (Task)", "Watchdog", "Tiefschlaf", "Spannungsabfall", "SDIO"};
    int r = (int)esp_reset_reason();
    return r >= 0 && r < 11 ? R[r] : "unbekannt";
#else
    return "unbekannt";
#endif
}
} // namespace

void diagThread(const char *name)
{
    strncpy(rtc.thread, name ? name : "", sizeof(rtc.thread) - 1);
    rtc.threadAt = millis();
    rtc.check = sum(rtc);
}

void diagCrumb(const char *what)
{
    strncpy(rtc.crumb, what ? what : "", sizeof(rtc.crumb) - 1);
    rtc.check = sum(rtc);
}

void diagTick()
{
    rtc.upSec = millis() / 1000;
#ifdef ARCH_ESP32
    uint32_t h = ESP.getFreeHeap() / 1024;
    if (h < rtc.minHeapKB)
        rtc.minHeapKB = h;
#endif
    rtc.check = sum(rtc);
}

void diagSaveBoot()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    char line[128];
    if (snap.valid) {
        snprintf(line, sizeof(line), "%s|%lu|%lu|%s|%lu|%s|%s\n", reasonText().c_str(), (unsigned long)snap.prev.upSec,
                 snap.prev.minHeapKB == UINT32_MAX ? 0UL : (unsigned long)snap.prev.minHeapKB, snap.prev.thread[0] ? snap.prev.thread : "-",
                 (unsigned long)snap.prev.threadAt, snap.prev.crumb[0] ? snap.prev.crumb : "-", THINKKIRA_VERSION);
    } else
        snprintf(line, sizeof(line), "%s|-|-|-|-|-|%s\n", reasonText().c_str(), THINKKIRA_VERSION);
    LOG_INFO("[Kira] Neustart-Protokoll: %s", line);
#ifdef FSCom
    std::string old = diagLog(); // neueste zuerst
    std::string out = line;
    size_t n = 1, pos = 0;
    while (n < KEEP && pos < old.size()) {
        size_t e = old.find('\n', pos);
        if (e == std::string::npos)
            e = old.size();
        out += old.substr(pos, e - pos) + "\n";
        pos = e + 1;
        n++;
    }
    concurrency::LockGuard g(spiLock);
    FSCom.mkdir("/kira");
    File f = FSCom.open(PATH, FILE_O_WRITE);
    if (f) {
        f.print(out.c_str());
        f.close();
    }
#endif
}

std::string diagLog()
{
    std::string t;
#ifdef FSCom
    concurrency::LockGuard g(spiLock);
    File f = FSCom.open(PATH, FILE_O_READ);
    if (f) {
        while (f.available() && t.size() < 2048)
            t += (char)f.read();
        f.close();
    }
#endif
    return t;
}
} // namespace ThinkKira
#endif
