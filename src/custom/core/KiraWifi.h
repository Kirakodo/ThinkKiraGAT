// ThinkKira – gemerkte WLANs: Jedes WLAN, mit dem sich das Gerät verbunden hat, wird gespeichert (/kira/wifi.txt,
// bis zu 8, zuletzt genutztes zuerst). Findet das Gerät sein eingestelltes WLAN nicht, sucht es ein gemerktes in der
// Nähe und verbindet sich damit.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef THINKKIRA
#include <stdint.h>
#include <string>
#include <vector>

namespace ThinkKira
{
constexpr int WIFI_SAVED_MAX = 8;
void wifiTick();                           // aus der Oberflächen-Schleife (etwa jede Sekunde)
std::vector<std::string> wifiSaved();      // Namen der gemerkten WLANs
bool wifiForget(int i);                    // gemerktes WLAN löschen
bool wifiSet(int i, const char *ssid, const char *psk, bool keepPsk); // i < 0: neu (hinten); keepPsk: Passwort behalten
std::string wifiCurrent();                 // verbundenes WLAN, sonst leer
std::string wifiSavedBlob();              // alle gemerkten WLANs „ssid<TAB>psk\n…“ (für den Updater)
bool wifiUseSaved();                       // kein WLAN eingestellt: erstes gemerktes übernehmen; false = keins da
} // namespace ThinkKira
#endif
