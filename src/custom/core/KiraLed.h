// ThinkKira – blaue LED: wann sie blinkt, stellt der Konfigurator ein (Einstellung ledm, ab 0.8.26).
// „LED-Hinweise“ (leds) bleibt der Hauptschalter am Gerät. Die rote LED ist der Meshtastic-Herzschlag.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef THINKKIRA
#include <stdint.h>

namespace ThinkKira
{
enum LedEvent : uint8_t {
    LED_MSG = 1,     // Nachricht empfangen: 1× kurz
    LED_ARRIVE = 2,  // Ziel erreicht: 3×
    LED_SOS = 4,     // SOS läuft (eigenes oder fremdes): alle 2 s doppelt
    LED_FIX = 8,     // GPS hat eine Position gefunden: 2×
    LED_TRACK = 16,  // Track läuft: alle 30 s kurz
    LED_LOWBAT = 32, // Akku unter 15 % ohne USB: alle 10 s kurz
};
constexpr uint8_t LED_DEFAULT = LED_MSG | LED_ARRIVE | LED_SOS;
void ledEvent(LedEvent e);                       // einmalige Ereignisse (Nachricht, Ziel, Fix)
void ledTick(bool sosActive, bool tracking);     // aus der Oberfläche, etwa jede Sekunde
} // namespace ThinkKira
#endif
