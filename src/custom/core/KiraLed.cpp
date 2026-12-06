// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA
#include "KiraLed.h"
#include "GPSStatus.h"
#include "KiraPower.h"
#include "KiraSettings.h"
#include "PowerStatus.h"
#include "configuration.h"
#include "main.h"

namespace ThinkKira
{
static void blink(int n, int onMs = 60)
{
#ifdef HAS_PCA9557
    io.digitalWrite(PCA_LED_ENABLE, HIGH);
    for (int i = 0; i < n; i++) {
        if (i)
            delay(120);
        io.digitalWrite(PCA_LED_NOTIFICATION, HIGH);
        delay(onMs);
        io.digitalWrite(PCA_LED_NOTIFICATION, LOW);
    }
#endif
}

static bool on(uint8_t bit)
{
    return settings().leds && (settings().ledMask & bit);
}

void ledEvent(LedEvent e)
{
    if (!on(e))
        return;
    blink(e == LED_ARRIVE ? 3 : e == LED_FIX ? 2 : 1, e == LED_ARRIVE ? 120 : 60);
}

void ledTick(bool sosActive, bool tracking)
{
    const uint32_t now = millis();
    static uint32_t sosAt = 0, trackAt = 0, batAt = 0;
    static bool hadFix = false;
    const bool fix = gpsStatus && gpsStatus->getHasLock();
    if (fix && !hadFix)
        ledEvent(LED_FIX);
    hadFix = fix;
    if (sosActive && on(LED_SOS) && now - sosAt >= 2000) {
        sosAt = now;
        blink(2, 80);
    }
    if (tracking && on(LED_TRACK) && now - trackAt >= 30000) {
        trackAt = now;
        blink(1, 40);
    }
    const int bat = batteryPercent();
    if (bat >= 0 && bat < 15 && powerStatus && !powerStatus->getHasUSB() && on(LED_LOWBAT) && now - batAt >= 10000) {
        batAt = now;
        blink(1, 40);
    }
}
} // namespace ThinkKira
#endif
