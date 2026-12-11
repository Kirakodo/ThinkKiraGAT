// ThinkKiraGAT – Wetter von WeatherNow (Kurzzeile "W1|…", siehe WeatherNow-Server format=kira).
// Kommt per Funk von einem anderen Gerät mit Internet (Port 288, Anfrage "WQ|lat|lon") oder vom Konfigurator ("wx|W1|…" auf Port 287).
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

namespace ThinkKira
{

constexpr int16_t WX_NONE = -32768;

struct Weather {
    bool valid = false;
    uint32_t time = 0; // Unix-Zeit vom Server
    uint32_t atMs = 0; // empfangen (millis)
    uint32_t from = 0; // Absender (0 = Konfigurator)
    char place[24] = {0};
    char desc[24] = {0};
    int16_t temp = WX_NONE, feel = WX_NONE, wind = WX_NONE, gust = WX_NONE, hum = WX_NONE, tmin = WX_NONE, tmax = WX_NONE,
            risk = WX_NONE;
    char rainMm[8] = {0}, rise[6] = {0}, set[6] = {0};
    char rainText[52] = {0};
    char bars[25] = {0}; // 24 × 5 min, '0'–'9'
};

const Weather &weather();
bool weatherSet(const char *line, uint32_t from); // "W1|…" übernehmen und speichern
bool weatherRequest();                            // Anfrage per Funk (false = keine Position)
uint32_t weatherAskedMs();                        // letzte Anfrage (0 = nie)
void weatherTick();                               // regelmäßig: alle 30 min neu anfragen
void weatherBegin();

} // namespace ThinkKira
