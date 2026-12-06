// SPDX-License-Identifier: GPL-3.0-only
#include "KiraDiag.h"
#include "KiraPower.h"
#include "KiraUpdate.h"
#include "KiraWifi.h"
#include "PowerStatus.h"
#include "NodeDB.h"
#include "configuration.h"
#include "custom/features.h"

#if HAS_WIFI
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_ota_ops.h>
#include <nvs.h>
#endif

namespace ThinkKira
{

static const char *REPO_PATH = "/Kirakodo/ThinkKiraM5/releases/latest";
static const char *BIN_URL = "https://github.com/Kirakodo/ThinkKiraM5/releases/latest/download/thinkkira-m5.bin";
static UpdateInfo info;
static uint32_t lastCheckMs = 0, wifiUpSinceMs = 0;
static volatile bool busy = false;
static bool starting = false;

bool updateStarting()
{
    return starting;
}

const UpdateInfo &updateInfo()
{
    return info;
}

bool versionNewer(const std::string &a, const std::string &b)
{
    int x[3] = {0}, y[3] = {0};
    sscanf(a.c_str(), "%d.%d.%d", &x[0], &x[1], &x[2]);
    sscanf(b.c_str(), "%d.%d.%d", &y[0], &y[1], &y[2]);
    for (int i = 0; i < 3; i++)
        if (x[i] != y[i])
            return x[i] > y[i];
    return false;
}

#if HAS_WIFI
// Liest „Location: …/releases/tag/v0.5.0“ aus der Weiterleitung. Nur die Versionsnummer wird gelesen; die
// Firmware selbst lädt der Updater mit Zertifikatsprüfung.
static void checkTask(void *)
{
    std::string tag, err;
    // bis zu 3 Versuche: GitHub schließt die Verbindung sofort nach der Antwort; manchmal geht dabei etwas verloren
    for (int attempt = 0; attempt < 3 && tag.empty(); attempt++) {
        if (attempt)
            vTaskDelay(pdMS_TO_TICKS(2000));
        WiFiClientSecure c;
        c.setInsecure();
        c.setTimeout(15);
        if (!c.connect("github.com", 443)) {
            // meist zu wenig zusammenhängender Speicher für die Verschlüsselung (ab 0.7.5 hilft der PSRAM)
            char b[32];
            snprintf(b, sizeof(b), "kein Netz, RAM %uK", (unsigned)(ESP.getMaxAllocHeap() / 1024));
            err = b;
            continue;
        }
        c.printf("HEAD %s HTTP/1.1\r\nHost: github.com\r\nUser-Agent: ThinkKira/%s\r\nConnection: close\r\n\r\n", REPO_PATH,
                 THINKKIRA_VERSION);
        uint32_t t0 = millis();
        // auch nach dem Schließen durch GitHub weiterlesen, solange noch Daten im Puffer sind
        while ((c.connected() || c.available()) && millis() - t0 < 15000) {
            if (!c.available()) {
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            String line = c.readStringUntil('\n');
            if (line.length() <= 1)
                break;
            String low = line;
            low.toLowerCase();
            if (low.startsWith("location:")) {
                int p = line.lastIndexOf("/tag/v");
                if (p >= 0) {
                    tag = line.substring(p + 6).c_str();
                    while (!tag.empty() && (tag.back() == '\r' || tag.back() == ' '))
                        tag.pop_back();
                }
            }
        }
        c.stop();
        err = tag.empty() ? "keine Version" : "";
    }
    if (!tag.empty())
        err.clear();
    if (err.empty()) {
        info.latest = tag;
        info.state = versionNewer(tag, THINKKIRA_VERSION) ? UpdState::AVAILABLE : UpdState::NONE;
    } else {
        info.error = err;
        info.state = UpdState::ERROR;
    }
    LOG_INFO("[Kira] Update-Prüfung: %s %s", tag.c_str(), err.c_str());
    busy = false;
    vTaskDelete(nullptr);
}
#endif

bool updateCheckNow()
{
#if HAS_WIFI
    if (!config.network.wifi_enabled || WiFi.status() != WL_CONNECTED)
        return false;
    if (busy)
        return true;
    busy = true;
    lastCheckMs = millis();
    info.state = UpdState::CHECKING;
    if (xTaskCreate(checkTask, "kiraUpd", 8192, nullptr, 1, nullptr) != pdPASS) {
        busy = false;
        info.state = UpdState::ERROR;
        info.error = "Kein Speicher";
    }
    return true;
#else
    return false;
#endif
}

void updateAutoCheck()
{
#if HAS_WIFI
    bool up = config.network.wifi_enabled && WiFi.status() == WL_CONNECTED;
    uint32_t now = millis();
    if (!up) {
        wifiUpSinceMs = 0;
        return;
    }
    if (!wifiUpSinceMs)
        wifiUpSinceMs = now;
    bool firstDue = !lastCheckMs && now - wifiUpSinceMs > 10 * 1000UL; // nach dem Einschalten: einmal, sobald WLAN steht
    bool againDue = lastCheckMs && now - lastCheckMs > 12 * 3600 * 1000UL;
    if (firstDue || againDue) {
        diagCrumb("Update-Pruefung");
        updateCheckNow();
        diagCrumb("");
    }
#endif
}

bool updateInstall(std::string &error)
{
#if HAS_WIFI
    if (!config.network.wifi_enabled || !*config.network.wifi_ssid) {
        error = "WLAN ist nicht eingerichtet";
        return false;
    }
    if (WiFi.status() != WL_CONNECTED) {
        error = "WLAN ist nicht verbunden";
        return false;
    }
    // Während des Downloads ist die alte Firmware schon überschrieben: Akku darf nicht leer werden
    int bat = batteryPercent();
    if (bat >= 0 && bat < 30 && !(powerStatus && powerStatus->getHasUSB())) {
        error = "Akku unter 30 %. Erst laden oder USB anstecken";
        return false;
    }
    const esp_partition_t *upd = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
    esp_app_desc_t d;
    // PlatformIO setzt als Projektname den Ordner „updater“ (bis 0.7.8 wurde nur „thinkkira-updater“ akzeptiert)
    if (!upd || esp_ota_get_partition_description(upd, &d) != ESP_OK || (strcmp(d.project_name, "thinkkira-updater") != 0 && strcmp(d.project_name, "updater") != 0)) {
        error = "Updater fehlt: einmal über den Loader installieren";
        return false;
    }
    nvs_handle_t h;
    if (nvs_open("tkupd", NVS_READWRITE, &h) != ESP_OK) {
        error = "Speicher nicht bereit";
        return false;
    }
    nvs_set_str(h, "ssid", config.network.wifi_ssid);
    nvs_set_str(h, "psk", config.network.wifi_psk);
    nvs_set_str(h, "url", BIN_URL);
    // Gemerkte WLANs als Ersatz, falls das WLAN während des Updates wegbricht (Updater ab 0.8.22)
    nvs_set_str(h, "alt", wifiSavedBlob().c_str());
    nvs_erase_key(h, "result");
    nvs_erase_key(h, "tries");
    nvs_commit(h);
    nvs_close(h);
    if (esp_ota_set_boot_partition(upd) != ESP_OK) {
        error = "Updater lässt sich nicht starten";
        return false;
    }
    starting = true;
    return true; // Neustart macht der Aufrufer (nach dem Zeichnen des Hinweises)
#else
    error = "Kein WLAN";
    return false;
#endif
}

std::string updateLastResult()
{
    std::string r;
#if HAS_WIFI
    nvs_handle_t h;
    if (nvs_open("tkupd", NVS_READWRITE, &h) == ESP_OK) {
        char b[64] = {0};
        size_t n = sizeof(b);
        if (nvs_get_str(h, "result", b, &n) == ESP_OK) {
            r = b;
            nvs_erase_key(h, "result");
            nvs_erase_key(h, "psk"); // Zugang nicht länger als nötig aufheben
            nvs_erase_key(h, "alt");
            nvs_commit(h);
        }
        nvs_close(h);
    }
#endif
    return r;
}

} // namespace ThinkKira
