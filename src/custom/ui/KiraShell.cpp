// ThinkKira – eigene Oberfläche (siehe KiraShell.h)
// SPDX-License-Identifier: GPL-3.0-only
#if defined(THINKKIRA) && defined(MESHTASTIC_INCLUDE_INKHUD)

#include "KiraShell.h"
#include "GPSStatus.h"
#include "NodeDB.h"
#include "PowerStatus.h"
#include "RTC.h"
#include "buzz.h"
#include "custom/core/KiraMap.h"
#include "custom/core/KiraMenu.h"
#include "custom/core/KiraMessages.h"
#include "custom/core/KiraNav.h"
#include "custom/core/KiraModule.h"
#include "custom/core/KiraRadio.h"
#include "custom/core/KiraSettings.h"
#include "custom/core/KiraSystem.h"
#include "custom/features.h"
#include "custom/core/KiraUpdate.h"
#include "custom/core/KiraTime.h"
#include "custom/core/KiraPower.h"
#include "custom/core/KiraAlarm.h"
#include "custom/core/KiraDiag.h"
#include "custom/ui/KiraLogo.h"
#include "custom/core/KiraGps.h"
#include "custom/core/KiraLang.h"
#include "custom/core/KiraLive.h"
#include "custom/core/KiraWifi.h"
#include "custom/core/KiraSaver.h"
#include "custom/core/KiraLed.h"
#if HAS_TELEMETRY && HAS_SENSOR && !MESHTASTIC_EXCLUDE_ENVIRONMENTAL_SENSOR
#include "modules/Telemetry/EnvironmentTelemetry.h"
#define KIRA_SENSORS 1
#endif
#include "gps/GeoCoord.h"
#include "main.h"
#if HAS_WIFI
#include "mesh/wifi/WiFiAPClient.h"
#include <WiFi.h>
#endif
#include "mesh/MeshService.h"
#include "modules/PositionModule.h"
#include <Arduino.h>
#include <algorithm>

namespace ThinkKira
{
using namespace NicheGraphics;

Shell *Shell::instance = nullptr;

static const char *const PAGE_NAMES[] = {"Start", "Nachrichten", "Navigation", "Karte", "Knoten", "Einstellungen", "Kompass"};
static constexpr uint32_t LIGHT_MS = 10 * 1000;      // Licht nach Tastendruck
static constexpr uint32_t OFF_HOLD_MS = 4000;        // Haupttaste halten = Ausschalten
static constexpr uint32_t SOS_HOLD_MS = 3000;        // Zweittaste halten = SOS
// Countdown und Wiederholung kommen aus den Einstellungen (Konfigurator: ThinkKira → SOS)
static uint32_t sosCountdownMs() { return ThinkKira::settings().sosDelay * 1000UL; }
static constexpr uint32_t SOS_HOOK_MS = 15000; // Webhooks bei SOS (eigene Einstellungen)
static uint32_t sosRepeatMs() { return ThinkKira::settings().sosRepeat * 1000UL; }
// Meter pro Pixel; Maßstab-Strich (50 px) = 20 m, 50 m, 100 m, 150 m, 400 m, 1 km. MAP_ZOOM_DEFAULT = bisherige nächste Stufe
static constexpr int MAP_ZOOMS = 6;
static const float MAP_SCALES[MAP_ZOOMS] = {0.4f, 1, 2, 3, 8, 20};

Shell::Shell(uint8_t mainPin, uint8_t auxPin, std::function<void(bool)> backlight)
    : OSThread("KiraShell"), mainPin(mainPin), auxPin(auxPin), backlight(backlight)
{
    instance = this;
    setInputsSubscribed(BUTTON_SHORT | BUTTON_LONG, true);
}

void Shell::onActivate()
{
    applyRefresh();
    lastKeyAt = millis();
    setIntervalFromNow(1000);
}

void Shell::onForeground()
{
    redraw(true);
}

// ---------------------------------------------------------------- Tasten

bool Shell::consumeSpecial()
{
    if (saverOn) {
        saverOn = false;
        redraw();
        return true;
    }
    if (alarmRing >= 0) {
        alarmRing = -1;
        infoOpen = false;
        redraw();
        return true;
    }
    if (sos != SOS_OFF) {
        stopSos();
        return true;
    }
    if (screenOff) {
        screenOff = false;
        redraw(true);
        return true;
    }
    if (infoOpen) {
        infoOpen = false;
        redraw();
        return true;
    }
    return false;
}

void Shell::keyDown()
{
    lightActivity();
    uint32_t now = millis();
    lastKeyAt = now;
    if (digitalRead(mainPin) == LOW && !mainDownAt)
        mainDownAt = now;
    if (digitalRead(auxPin) == LOW && !auxDownAt)
        auxDownAt = now;
    holdHandled = false;
    setIntervalFromNow(100); // Halten messen
}

// Tastenbelegung aus dem Designer: keys = [Haupt kurz, Haupt lang, Zweit kurz, Zweit lang, Haupt 4 s, Zweit 3 s]
// Rollen: n weiter, p zurück, m Menü/Auswählen, h Startseite, l Licht, x nichts; Halten: o Ausschalten, s SOS, x nichts
void Shell::onButtonShortPress()
{
    tap(0);
}

// Kurzer Druck: ist für die Taste ein Doppelklick belegt, kurz auf den zweiten Druck warten
static constexpr uint32_t DOUBLE_MS = 400;
void Shell::tap(uint8_t btn)
{
    const char *k = ThinkKira::settings().keys;
    char single = k[btn ? 2 : 0], dbl = k[6 + btn];
    uint32_t now = millis();
    if (pendingTap >= 0 && pendingTap != (int8_t)btn) { // andere Taste: wartenden Druck erst ausführen
        int8_t b = pendingTap;
        pendingTap = -1;
        gesture(k[b ? 2 : 0]);
    }
    bool special = saverOn || screenOff || alarmRing >= 0 || sos != SOS_OFF || infoOpen;
    if (dbl == 'x' || !dbl || special) {
        gesture(single);
        return;
    }
    if (pendingTap == (int8_t)btn && now - pendingAt < DOUBLE_MS) {
        pendingTap = -1;
        gesture(dbl);
        return;
    }
    pendingTap = (int8_t)btn;
    pendingAt = now;
    setIntervalFromNow(50);
}

void Shell::onButtonLongPress()
{
    gesture(ThinkKira::settings().keys[1]);
}

void Shell::auxShort()
{
    playChirp();
    tap(1);
}

void Shell::auxLong()
{
    playBoop();
    gesture(ThinkKira::settings().keys[3]);
}

void Shell::gesture(char role)
{
    ThinkKira::noteActivity();
    if (holdHandled || consumeSpecial())
        return;
    if (role == 'h') {
        goHome();
        return;
    }
    if (role == 'l') {
        runAction("light.toggle");
        toast(actionLabel("light.toggle"));
        return;
    }
    if (role == 'v') { // Bildschirmschoner sofort
        stack.clear();
        saverOn = true;
        saverMinute = 0;
        redrawPassive();
        return;
    }
    if (role == 'a' || role == 'r' || role == 'g' || role == 'w') {
        static const char *const IDS[] = {"screen.off", "display.clean", "pos.send", "nav.wpsave"};
        runAction(IDS[role == 'a' ? 0 : role == 'r' ? 1 : role == 'g' ? 2 : 3]);
        return;
    }
    if (stack.empty() && mapPan && page == P_MAP) {
        // Karte bewegen: Weiter = schieben, Zurück = Richtung drehen, Menü = Zoom, Startseite = fertig
        if (role == 'n') {
            static const int8_t DY[] = {1, 0, -1, 0}, DX[] = {0, 1, 0, -1};
            float step = MAP_SCALES[mapZoom] * 70; // Meter, ca. ein Drittel des Bildschirms
            mapLat += (int32_t)(DY[mapDir] * step / 110540.0f * 1e7f);
            mapLon += (int32_t)(DX[mapDir] * step / (111320.0f * cosf(mapLat * 1e-7f * (float)M_PI / 180)) * 1e7f);
        } else if (role == 'p')
            mapDir = (mapDir + 1) % 4;
        else if (role == 'm')
            mapZoom = (mapZoom + 1) % MAP_ZOOMS;
        redraw();
        return;
    }
    if (stack.empty()) {
        if (role == 'n')
            changePage(+1);
        else if (role == 'p')
            changePage(-1);
        else if (role == 'm')
            openPageMenu();
        return;
    }
    Menu &m = stack.back();
    if (role == 'n') {
        if (!m.items.empty())
            m.sel = (m.sel + 1) % m.items.size();
    } else if (role == 'p') {
        stack.pop_back();
    } else if (role == 'm') {
        if (m.items.empty())
            return;
        auto action = m.items[m.sel].action; // Kopie: die Aktion darf den Stapel ändern
        if (action)
            action();
    }
    redraw();
}

// ---------------------------------------------------------------- Ablauf

int32_t Shell::runOnce()
{
    uint32_t now = millis();
    bool needFast = false;
    ThinkKira::diagTick(); // Neustart-Protokoll: Lebenszeichen
    if (pendingTap >= 0) { // kein zweiter Druck gekommen: einfacher Druck
        if (now - pendingAt >= DOUBLE_MS) {
            int8_t b = pendingTap;
            pendingTap = -1;
            gesture(ThinkKira::settings().keys[b ? 2 : 0]);
        } else
            needFast = true;
    }
    if (now > 15000) {
        ThinkKira::diagSaveBoot();       // einmal: letzten Lauf ins Protokoll
        ThinkKira::renameDefaultOwner(); // einmal: alten Standardnamen ersetzen
    }

    // Halten messen (4 s Ausschalten, 3 s SOS)
    if (mainDownAt || auxDownAt) {
        needFast = true;
        bool mainHeld = digitalRead(mainPin) == LOW, auxHeld = digitalRead(auxPin) == LOW;
        if (!mainHeld)
            mainDownAt = 0;
        if (!auxHeld)
            auxDownAt = 0;
        const char *k = ThinkKira::settings().keys;
        char hold = 0;
        if (mainDownAt && !holdHandled && now - mainDownAt >= OFF_HOLD_MS)
            hold = k[4];
        else if (auxDownAt && !holdHandled && now - auxDownAt >= SOS_HOLD_MS)
            hold = k[5];
        if (hold == 'o') {
            holdHandled = true;
            showInfo("Ausschalten", {"ThinkKira wird", "ausgeschaltet …"});
            playShutdownMelody();
            shutdownAtMsec = now + 1500;
        } else if (hold == 's' && sos == SOS_OFF) {
            holdHandled = true;
            startSos();
        }
    }

    // SOS
    if (sos == SOS_COUNTDOWN) {
        needFast = true;
        uint32_t left = sosCountdownMs() - std::min(sosCountdownMs(), now - sosStart);
        static uint32_t lastSec = 0;
        uint32_t sec = (left + 999) / 1000;
        if (sec != lastSec) {
            lastSec = sec;
            playBeep();
            redrawPassive();
        }
        if (left == 0)
            activateSos();
    } else if (sos == SOS_ACTIVE && now - sosLastSend >= sosRepeatMs()) {
        sendSos();
        redrawPassive();
    } else if (sos == SOS_ACTIVE && ThinkKira::settings().sosMode == 2 && now - sosHookSend >= SOS_HOOK_MS) {
        ThinkKira::sosWebhooks(ThinkKira::settings().sosText, true); // Webhooks öfter als Funk (kein Duty-Cycle)
        sosHookSend = now;
    }
    if (sos != SOS_OFF)
        ThinkKira::gpsFastFor(10000); // Position so frisch wie möglich (GPS alle 2 s)

    // Licht nach Tastendruck wieder aus; „immer an“ gilt nur, solange kein Bildschirmschoner läuft (Akku)
    ThinkKira::Settings &s = ThinkKira::settings();
    // „Licht aus nach“ (ab 0.8.17): Automatik = wie bisher, sonst nach x min ohne Taste, „nie“ = bleibt an (auch im Schoner)
    const bool dark = saverOn || screenOff;
    const ThinkKira::LightMode lm = lightMode();
    const uint32_t tmo = lightTimeoutMs(lm);
    const bool never = tmo == UINT32_MAX;
    if (lm == LIGHT_ALWAYS) {
        const bool want = (never || !dark) && (never || tmo == 0 || now - lastKeyAt < tmo);
        if (want != lightOn)
            setLight(want);
    } else if (lightOn && (lm == LIGHT_OFF || (!never && (int32_t)(now - lightUntil) >= 0)))
        setLight(false);

    // Updates: Ergebnis des letzten Updates einmal melden, regelmäßig nach neuer Version sehen
    static bool updResultShown = false;
    if (!updResultShown && now > 8000) {
        updResultShown = true;
        std::string r = ThinkKira::updateLastResult();
        if (r == "ok")
            showInfo("Update", {"Installiert:", "ThinkKira " THINKKIRA_VERSION});
        else if (!r.empty()) {
            std::string why = r.substr(r.find(':') + 1), detail;
            size_t c = why.find(": ");
            if (c != std::string::npos) { // „Download: S2 HTTP 302 …“ → zwei Zeilen
                detail = why.substr(c + 2);
                why = why.substr(0, c);
            }
            showInfo("Update fehlgeschlagen", {why, detail, "Die bisherige Firmware läuft weiter."});
        }
    }
    ThinkKira::updateAutoCheck();
    ThinkKira::liveTick();
    ThinkKira::wifiTick();
    ThinkKira::batteryTick();
    {
        static uint32_t ledAt = 0;
        if (now - ledAt >= 1000) {
            ledAt = now;
            ThinkKira::ledTick(sos == SOS_ACTIVE || (kiraMessages && kiraMessages->sos().active && millis() - kiraMessages->sos().atMs < 30 * 60 * 1000UL), kiraNav && kiraNav->tracking());
        }
    }
    // Energie-Menü offen: Akku-Zeilen alle 30 s auffrischen (nur neu zeichnen, wenn sich ein Text geändert hat)
    static uint32_t energyAt = 0;
    if (!stack.empty() && stack.back().title == "Energie" && now - energyAt >= 30000) {
        energyAt = now;
        Menu m = buildProfileMenu();
        Menu &cur = stack.back();
        bool same = m.items.size() == cur.items.size();
        for (size_t i = 0; same && i < m.items.size(); i++)
            same = m.items[i].label == cur.items[i].label;
        if (!same) {
            m.sel = std::min<int>(cur.sel, (int)m.items.size() - 1);
            cur = m;
            redraw();
        }
    }
    static ThinkKira::UpdState lastUpd = ThinkKira::UpdState::IDLE;
    if (ThinkKira::updateInfo().state != lastUpd) {
        lastUpd = ThinkKira::updateInfo().state;
        // Neue Version: einmal pro Version als Hinweis zeigen (stört kein offenes Menü und kein SOS, dann nur kurz)
        static std::string shownFor;
        if (lastUpd == ThinkKira::UpdState::AVAILABLE && shownFor != ThinkKira::updateInfo().latest) {
            shownFor = ThinkKira::updateInfo().latest;
            if (stack.empty() && sos == SOS_OFF)
                showInfo("Update verfügbar", {"Version " + shownFor + " ist da.", "Installiert: " THINKKIRA_VERSION,
                                               "Installieren:", "Einstellungen → Update"});
            else
                toast("Update " + shownFor + " verfügbar");
        }
        if (!stack.empty() && stack.back().title == "Update")
            showUpdateMenu(); // Menü mit neuem Stand zeigen
    }

    // SOS eines anderen Geräts: einmal pro SOS melden und Hinnavigieren anbieten
    if (kiraMessages && sos == SOS_OFF && alarmRing < 0) {
        const ThinkKira::KiraMessageModule::Sos &so = kiraMessages->sos();
        if (so.starts != sosInSeen && so.active) {
            sosInSeen = so.starts;
            sosAlert();
        } else if (sosInWasActive && !so.active) {
            toast("SOS beendet: " + nodeName(so.from));
        }
        sosInWasActive = so.active;
    }
    // SOS eines Geräts auf der Live-Seite (per WLAN gelesen)
    if (sos == SOS_OFF && alarmRing < 0 && ThinkKira::liveSosSeq() != liveSosSeen) {
        liveSosSeen = ThinkKira::liveSosSeq();
        sosAlertLive(ThinkKira::liveSosFrom());
    }

    // Wecker: zur eingestellten Minute klingeln, bis eine Taste gedrückt wird (höchstens 2 min)
    int due = ThinkKira::alarmDue(getValidTime(RTCQualityDevice, true));
    if (due >= 0 && sos == SOS_OFF) {
        const ThinkKira::Alarm &a = ThinkKira::alarms()[due];
        char hm[12];
        snprintf(hm, sizeof(hm), "%s", formatClock(a.hour, a.minute).c_str());
        alarmRing = due;
        alarmStart = now;
        alarmBeep = 0;
        screenOff = false;
        stack.clear();
        lightActivity();
        showInfo("Wecker " + std::string(hm), {a.label, "", "Taste drücken = aus"});
    }
    if (alarmRing >= 0) {
        if (now - alarmStart > 120000) {
            alarmRing = -1;
        } else if (now - alarmBeep >= 3000) {
            alarmBeep = now;
            playLongBeep();
        }
    }

    // Kurzmeldung ausblenden
    if (toastUntil && (int32_t)(now - toastUntil) >= 0) {
        toastUntil = 0;
        toastText.clear();
        redrawPassive();
    }

    if (s.refresh != lastRefresh) { // Einstellung kann auch vom Konfigurator kommen
        lastRefresh = s.refresh;
        applyRefresh();
    }
    // Bildschirmschoner nach einigen Minuten ohne Tastendruck
    uint32_t saverMs = ThinkKira::saverMinutes(s.saver) * 60000UL;
    if (saverMs && !saverOn && !screenOff && sos == SOS_OFF && alarmRing < 0 && now - lastKeyAt > saverMs) {
        saverOn = true;
        saverMinute = 0;
        redrawPassive();
    }
    if (saverOn) {
        uint32_t minute = getValidTime(RTCQualityDevice, true) / 60;
        int unread = kiraMessages ? kiraMessages->unread() : 0;
        if (minute != saverMinute || unread != lastUnread) {
            saverMinute = minute;
            lastUnread = unread;
            redrawPassive();
        }
        return 1000;
    }

    // Laufschrift der markierten Zeile: 3 s Anfang zeigen, dann gleichmäßig nach links durchlaufen (150 Pixel/s, so
    // flüssig wie das E-Ink neu zeichnen kann), 2 s Ende zeigen, zurück an den Anfang; 3 Durchgänge
    if (isForeground() && !stack.empty() && !infoOpen && !screenOff && sos == SOS_OFF) {
        const Menu &m = stack.back();
        const uint32_t key = (uint32_t)stack.size() * 100000u + (uint32_t)m.sel * 100u + (uint32_t)m.items.size();
        if (key != mqKey) {
            mqKey = key;
            mqStart = now;
            mqRounds = 0;
            mqOffset = 0;
        } else if (mqMax > 0 && mqRounds < 3) {
            needFast = true;
            const uint32_t t = now - mqStart;
            const uint32_t runMs = (uint32_t)mqMax * 20 / 3; // 150 Pixel pro Sekunde (bis 0.8.18: 50)
            int16_t off = 0;
            if (t >= 3000) {
                off = (int16_t)std::min<uint32_t>((t - 3000) * 3 / 20, mqMax);
                if (t >= 3000 + runMs + 2000) { // Ende 2 s gezeigt: zurück an den Anfang
                    mqStart = now;
                    mqRounds++;
                    off = 0;
                }
            }
            if (off != mqOffset && (off == 0 || off == mqMax || off - mqOffset >= 4)) { // kleinste Schritte 4 Pixel
                mqOffset = off;
                redrawPassive();
            }
        }
    } else
        mqKey = 0;

    // Inhalte aktualisieren (nur wenn sich etwas geändert hat; E-Ink schonen)
    if (s.uiRev != lastUiRev) {
        lastUiRev = s.uiRev;
        stack.clear(); // Menüs können neu geladen worden sein
        if (!((s.pages | 0x20) & (1 << page)))
            page = homePage();
        redraw(true);
    } else if (!((s.pages | 0x20) & (1 << page))) { // z. B. nach dem Start, wenn die Startseite ausgeblendet ist
        page = homePage();
        redraw(true);
    }

    // Neue oder gelöschte Offline-Karte: offene Karten-Seite sofort neu zeichnen (sonst blieb „Keine Offline-Karte“
    // nach dem Hochladen stehen, bis man sich bewegte oder eine Taste drückte)
    static uint8_t shownMapRev = 0;
    if (mapFile().rev != shownMapRev) {
        shownMapRev = mapFile().rev;
        if (isForeground() && stack.empty() && !saverOn && !screenOff && !infoOpen && page == P_MAP)
            redraw(true);
    }

    // Karte: neu zeichnen, wenn sich der eigene Punkt sichtbar bewegt hat; „am Rand“: Ausschnitt neu ausrichten
    if (isForeground() && stack.empty() && !saverOn && !screenOff && !infoOpen && page == P_MAP && !mapPan && !mapFree &&
        (localPosition.latitude_i || localPosition.longitude_i)) {
        const float scale = MAP_SCALES[mapZoom];
        auto meters = [](int32_t la1, int32_t lo1, int32_t la2, int32_t lo2) {
            return GeoCoord::latLongToMeter(la1 * 1e-7, lo1 * 1e-7, la2 * 1e-7, lo2 * 1e-7);
        };
        uint8_t follow = ThinkKira::settings().mapFollow;
        if (follow == 1 && (followLat || followLon) &&
            meters(followLat, followLon, localPosition.latitude_i, localPosition.longitude_i) > scale * 70) {
            followLat = localPosition.latitude_i; // fast am Rand: neu mittig
            followLon = localPosition.longitude_i;
            redrawPassive();
        } else if (meters(lastMapLat, lastMapLon, localPosition.latitude_i, localPosition.longitude_i) > scale * 6)
            redrawPassive(); // eigener Punkt (bzw. bei „immer“ der Ausschnitt) hat sich bewegt
    }

    // Richtung und Tempo brauchen häufige GPS-Positionen: solange so eine Seite zu sehen ist, GPS schnell – aber nur bis
    // 5 min nach dem letzten Tastendruck (ohne Bildschirmschoner lief das GPS sonst dauerhaft alle 2 s; Navigation selbst
    // hält GPS ohnehin schnell)
    if (isForeground() && stack.empty() && !saverOn && !screenOff && (page == P_NAV || page == P_COMPASS || page == P_MAP) &&
        now - lastKeyAt < 5 * 60 * 1000UL)
        ThinkKira::gpsFastFor(20000);

    if (isForeground() && stack.empty() && !infoOpen && !screenOff && sos == SOS_OFF) {
        int cnt = kiraMessages ? kiraMessages->count() : 0, unread = kiraMessages ? kiraMessages->unread() : 0;
        uint32_t minute = getValidTime(RTCQualityDevice, true) / 60;
        if (cnt != lastMsgCount || unread != lastUnread) {
            lastMsgCount = cnt;
            lastUnread = unread;
            if (page == P_MSG && kiraMessages)
                kiraMessages->markRead();
            redrawPassive();
        } else if (page == P_START && minute != lastMinute) {
            lastMinute = minute;
            redrawPassive();
        } else if (!(page == P_MAP && mapPan) && barSig() != lastBarSig) {
            lastBarSig = barSig(); // nicht erst beim Zeichnen: sonst jede Sekunde neu, falls nicht gezeichnet wird
            redrawPassive();       // Uhrzeit, Akku, GPS, WLAN, Bluetooth in der Statuszeile
        } else if (kiraNav && (page == P_NAV || page == P_COMPASS || page == P_START || (page == P_MAP && !mapPan))) {
            // Navigation: nur neu zeichnen, wenn sich die Anzeige sichtbar ändert (höchstens 1×/s)
            const NavInfo &n = kiraNav->info();
            uint32_t sig = (uint32_t)(n.course / 10) ^ ((uint32_t)(n.bearing / 10) << 6) ^ ((uint32_t)(n.distance / 10) << 12) ^
                           ((uint32_t)n.moving << 30) ^ ((uint32_t)n.haveTarget << 31) ^ ((uint32_t)kiraNav->rev << 24) ^
                           ((uint32_t)n.havePos << 29) ^ ((uint32_t)n.speedKmh << 18);
            if (sig != lastNavSig) {
                lastNavSig = sig;
                redrawPassive();
            }
        }
    }
    if (kiraNav && kiraNav->safeStart) {
        kiraNav->safeStart = false;
        showInfo("Abgesicherter Start", {"Ziel, Route und Track", "wurden gelöscht."});
    }
    if (kiraNav && kiraNav->legFlag) { // Routenpunkt erreicht, geht automatisch weiter
        kiraNav->legFlag = false;
        playChirp();
        toast(std::string("Weiter: ") + kiraNav->target().name);
        redraw();
    }
    if (kiraNav && kiraNav->arrivedFlag) {
        kiraNav->arrivedFlag = false;
        showInfo("Ziel erreicht", {"Du bist angekommen.", "Die Navigation ist beendet."});
        redraw(true);
    }
    return needFast ? 100 : 1000;
}

// Nach Tastendruck: die Anzeige wählt selbst (meist schnell, ab und zu ein vollständiges Auffrischen gegen Schlieren).
// So passiert das Auffrischen (kurzes Schwarz-Weiß-Blinken) nur, wenn man ohnehin gerade bedient.
void Shell::redraw(bool full)
{
    // „Bildschirm auffrischen“ gilt bis zum nächsten Zeichnen, auch wenn danach noch redraw() kommt (z. B. nach der Menüaktion)
    if (forceFull)
        return requestUpdate(Drivers::EInk::UpdateTypes::FULL);
    if (!ThinkKira::settings().refresh) // Auffrischen aus: nie blinken
        return requestUpdate(Drivers::EInk::UpdateTypes::FAST);
    requestUpdate(full ? Drivers::EInk::UpdateTypes::FULL : Drivers::EInk::UpdateTypes::UNSPECIFIED);
}

// Einstellung „Auffrischen“ an die Anzeige weitergeben
void Shell::applyRefresh()
{
    uint8_t n = ThinkKira::refreshEvery(ThinkKira::settings().refresh);
    NicheGraphics::InkHUD::InkHUD::getInstance()->setDisplayResilience(n ? n : 255, 1.5);
}

// Von selbst (Uhr, Statuszeile, Navigation, neue Nachricht): immer schnell, nie Blinken
void Shell::redrawPassive()
{
    requestUpdate(forceFull ? Drivers::EInk::UpdateTypes::FULL : Drivers::EInk::UpdateTypes::FAST);
}

// Seitenreihenfolge aus dem Designer (Ziffern 0–5); ausgeschaltete Seiten werden übersprungen
static int orderPos(Shell::Page p)
{
    const char *o = ThinkKira::settings().order;
    for (int i = 0; i < Shell::P_COUNT; i++)
        if (o[i] - '0' == p)
            return i;
    return 0;
}

// Erste Seite: Start, oder (Start ausgeblendet) die erste eingeschaltete Seite der Reihenfolge
Shell::Page Shell::homePage()
{
    uint8_t mask = ThinkKira::settings().pages | 0x20;
    if (mask & 1)
        return P_START;
    for (const char *o = ThinkKira::settings().order; *o; o++)
        if (mask & (1 << (*o - '0')))
            return (Page)(*o - '0');
    return P_SET;
}

void Shell::changePage(int dir)
{
    uint8_t mask = ThinkKira::settings().pages | 0x20;
    const char *o = ThinkKira::settings().order;
    int pos = orderPos(page);
    for (int i = 0; i < P_COUNT; i++) {
        pos = (pos + dir + P_COUNT) % P_COUNT;
        page = (Page)(o[pos] - '0');
        if (mask & (1 << page))
            break;
    }
    if (page == P_MSG && kiraMessages)
        kiraMessages->markRead();
    redraw();
}

void Shell::goHome()
{
    if (mapPan && page == P_MAP) { // aus dem Verschieben-Modus erst zurück zur Karte
        mapPan = false;
        redraw();
        return;
    }
    stack.clear();
    infoOpen = false;
    page = homePage();
    redraw();
}

void Shell::pushMenu(const Menu &m)
{
    if (stack.size() >= 2) // höchstens 2 Ebenen: die oberste ersetzen
        stack.back() = m;
    else
        stack.push_back(m);
    redraw();
}

void Shell::closeMenus()
{
    stack.clear();
    redraw();
}

void Shell::showInfo(const std::string &title, const std::vector<std::string> &lines)
{
    infoTitle = title;
    infoLines = lines;
    infoOpen = true;
    stack.clear();
    redraw();
}

void Shell::toast(const std::string &text)
{
    toastText = text;
    toastUntil = millis() + (text.size() > 24 ? 5000 : 3000); // längere Texte etwas länger zeigen
    redraw();
}

void Shell::setLight(bool on)
{
    lightOn = on;
    if (backlight)
        backlight(on);
}

// Profil Tour: „immer an“ gilt dort als „bei Taste“ (Akku), die Einstellung selbst bleibt
ThinkKira::LightMode Shell::lightMode() const
{
    const ThinkKira::LightMode l = ThinkKira::settings().light;
    return l == LIGHT_ALWAYS && ThinkKira::settings().profile == ThinkKira::PROF_TOUR ? LIGHT_ON_KEY : l;
}

uint32_t Shell::lightTimeoutMs(ThinkKira::LightMode lm) const
{
    static const uint32_t MIN[] = {0, 1, 2, 5, 10};
    const uint8_t o = ThinkKira::settings().lightOff;
    if (o >= 5)
        return UINT32_MAX; // nie
    if (o == 0)
        return lm == LIGHT_ON_KEY ? LIGHT_MS : 0; // Automatik: bei Taste 10 s, immer an bis zum Schoner
    return MIN[o] * 60000UL;
}

void Shell::lightActivity()
{
    const ThinkKira::LightMode lm = lightMode();
    if (lm == LIGHT_ON_KEY) {
        lightUntil = millis() + lightTimeoutMs(lm);
        if (!lightOn)
            setLight(true);
    } else if (lm == LIGHT_ALWAYS && !lightOn)
        setLight(true); // nach Ablauf von „Licht aus nach“: Taste schaltet wieder ein
}

// ---------------------------------------------------------------- SOS

void Shell::startSos()
{
    sos = SOS_COUNTDOWN;
    sosStart = millis();
    sosCount = 0;
    stack.clear();
    infoOpen = false;
    setIntervalFromNow(100);
    redraw(true);
}

void Shell::activateSos()
{
    const ThinkKira::Settings &st = ThinkKira::settings();
    sos = SOS_ACTIVE;
    sosCount = 0;
    if (st.liveUrl[0]) // Live-Link eingetragen: bei SOS immer Live an (Sven 1.12.), danach zurück
        ThinkKira::liveSos(true);
    sendSos();
    redraw(true);
}

void Shell::stopSos()
{
    bool wasActive = sos == SOS_ACTIVE;
    sos = SOS_OFF;
    const ThinkKira::Settings &st = ThinkKira::settings();
    if (wasActive) {
        if (kiraMessages && (st.sosMode != 2 || st.sosMesh))
            kiraMessages->send("SOS beendet - alles in Ordnung.", NODENUM_BROADCAST, st.sosChannel);
        if (st.sosMode == 2)
            ThinkKira::sosWebhooks("SOS beendet - alles in Ordnung.", false);
    }
    if (wasActive && st.liveUrl[0])
        ThinkKira::liveSos(false);
    toast(wasActive ? "SOS beendet" : "SOS abgebrochen");
    redraw(true);
}

void Shell::sendSos()
{
    char text[160];
    const ThinkKira::Settings &st = ThinkKira::settings();
    if (localPosition.latitude_i || localPosition.longitude_i)
        snprintf(text, sizeof(text), "%s bei %.5f, %.5f (https://osm.org/?mlat=%.5f&mlon=%.5f)", st.sosText, localPosition.latitude_i * 1e-7,
                 localPosition.longitude_i * 1e-7, localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7);
    else
        snprintf(text, sizeof(text), "%s - Position unbekannt (kein GPS)", st.sosText);
    bool mesh = st.sosMode != 2 || st.sosMesh;
    if (kiraMessages && mesh)
        kiraMessages->send(text, NODENUM_BROADCAST, st.sosChannel);
    if (positionModule && mesh)
        positionModule->sendOurPosition();
    if (st.sosMode == 2)
        ThinkKira::sosWebhooks(st.sosText, true);
    sosLastSend = sosHookSend = millis();
    sosCount++;
    playLongBeep();
}

void Shell::sosAlert()
{
    const ThinkKira::KiraMessageModule::Sos &so = kiraMessages->sos();
    uint32_t from = so.from;
    std::string name = nodeName(from);
    saverOn = false;
    screenOff = false;
    infoOpen = false;
    stack.clear();
    lightActivity();
    playLongBeep();
    Menu m;
    m.title = "SOS von " + name;
    m.items.push_back({"Hinnavigieren", [this, from, name]() {
                           Target t;
                           t.kind = TARGET_NODE;
                           t.node = from;
                           strncpy(t.name, ("SOS " + name).c_str(), sizeof(t.name) - 1);
                           const ThinkKira::KiraMessageModule::Sos &s = kiraMessages->sos();
                           t.lat = s.lat;
                           t.lon = s.lon;
                           meshtastic_PositionLite p;
                           if (!t.lat && !t.lon && nodeDB->copyNodePosition(from, p)) {
                               t.lat = p.latitude_i;
                               t.lon = p.longitude_i;
                           }
                           if (!kiraNav || (!t.lat && !t.lon)) {
                               toast("SOS ohne Position");
                               return;
                           }
                           kiraNav->setTarget(t);
                           stack.clear();
                           page = P_NAV;
                           redraw(true);
                       }});
    m.items.push_back({"Nachrichten zeigen", [this]() {
                           stack.clear();
                           page = P_MSG;
                           redraw(true);
                       }});
    m.items.push_back({"Schließen", [this]() { closeMenus(); }});
    pushMenu(m);
}

void Shell::navToLive(uint32_t id, const std::string &name)
{
    Target t;
    t.kind = TARGET_LIVE;
    t.node = id;
    strncpy(t.name, name.c_str(), sizeof(t.name) - 1);
    if (!kiraNav || !ThinkKira::liveDevPos(id, t.lat, t.lon) || (!t.lat && !t.lon)) {
        toast("Live-Gerät ohne Position");
        return;
    }
    kiraNav->setTarget(t);
    stack.clear();
    page = P_NAV;
    redraw(true);
}

void Shell::sosAlertLive(uint32_t id)
{
    ThinkKira::LiveDev d[ThinkKira::LIVE_DEV_MAX];
    int n = ThinkKira::liveDevices(d, ThinkKira::LIVE_DEV_MAX);
    std::string name;
    for (int i = 0; i < n; i++)
        if (d[i].id == id)
            name = d[i].name;
    if (name.empty())
        return;
    saverOn = false;
    screenOff = false;
    infoOpen = false;
    stack.clear();
    lightActivity();
    playLongBeep();
    Menu m;
    m.title = "SOS (Live): " + name;
    m.items.push_back({"Hinnavigieren", [this, id, name]() { navToLive(id, "SOS " + name); }});
    m.items.push_back({"Schließen", [this]() { closeMenus(); }});
    pushMenu(m);
}

// ---------------------------------------------------------------- Hilfen

std::string Shell::nodeName(uint32_t num)
{
    if (num == NODENUM_BROADCAST)
        return "Alle";
    meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(num);
    if (n && nodeInfoLiteHasUser(n) && n->long_name[0])
        return parse(n->long_name);
    return hexifyNodeNum(num);
}

std::string Shell::ago(uint32_t ms)
{
    uint32_t s = ms / 1000;
    char b[16];
    if (s < 60)
        snprintf(b, sizeof(b), "%us", (unsigned)s);
    else if (s < 3600)
        snprintf(b, sizeof(b), "%um", (unsigned)(s / 60));
    else if (s < 86400)
        snprintf(b, sizeof(b), "%uh", (unsigned)(s / 3600));
    else
        snprintf(b, sizeof(b), "%ud", (unsigned)(s / 86400));
    return b;
}

// ---------------------------------------------------------------- Menüs

void Shell::openPageMenu()
{
    const std::vector<MenuEntry> &def = pageMenu(page);
    if (def.empty()) {
        toast("Kein Menü auf dieser Seite");
        return;
    }
    pushMenu(buildMenu(page == P_START ? "Start" : PAGE_NAMES[page], def));
}

// Baut ein Menü aus den Designer-Daten. Untermenüs werden erst beim Öffnen gebaut (Texte bleiben aktuell).
Shell::Menu Shell::buildMenu(const std::string &title, const std::vector<MenuEntry> &entries)
{
    Menu m{title, {}};
    for (const MenuEntry &e : entries) {
        if (e.action.empty()) {
            std::vector<MenuEntry> sub = e.sub; // Kopie: das Menü kann vom Designer ersetzt werden
            std::string t = e.label;
            m.items.push_back({t, [this, t, sub]() { pushMenu(buildMenu(t, sub)); }});
        } else {
            std::string id = e.action, custom = e.label;
            // „Navigation beenden“ nur zeigen, wenn eine läuft
            if ((id == "nav.stop" || id == "nav.pause") && !(kiraNav && kiraNav->target().kind != ThinkKira::TARGET_NONE))
                continue;
            // Zoom nur anbieten, solange es noch weiter geht
            if ((id == "map.zoomin" && mapZoom == 0) || (id == "map.zoomout" && mapZoom >= MAP_ZOOMS - 1))
                continue;
            m.items.push_back({custom.empty() ? actionLabel(id) : custom, [this, id, custom]() {
                                   size_t depth = stack.size();
                                   int sel = depth ? stack.back().sel : 0;
                                   bool stay = runAction(id);
                                   // Schalter bleiben im Menü; Standardtext an den neuen Zustand anpassen
                                   if (stay && custom.empty() && stack.size() == depth && depth && sel < (int)stack.back().items.size())
                                       stack.back().items[sel].label = actionLabel(id);
                               }});
        }
    }
    return m;
}

std::string Shell::actionLabel(const std::string &id)
{
    ThinkKira::Settings &s = ThinkKira::settings();
    bool mute = config.device.buzzer_mode == meshtastic_Config_DeviceConfig_BuzzerMode_DISABLED;
    if (id == "light.toggle")
        return s.light == LIGHT_ALWAYS ? "Licht: an (aus im Schoner)" : "Licht: bei Taste";
    if (id == "light.timeout") {
        static const char *const T[] = {"Licht aus nach: Automatik", "Licht aus nach: 1 min", "Licht aus nach: 2 min",
                                        "Licht aus nach: 5 min",     "Licht aus nach: 10 min", "Licht aus nach: nie"};
        return T[s.lightOff % 6];
    }
    if (id == "light.onoff")
        return s.light == LIGHT_OFF ? "Beleuchtung: aus" : "Beleuchtung: an";
    if (id == "light.cycle") {
        static const char *const L[] = {"Licht: aus", "Licht: bei Taste", "Licht: immer"};
        return L[s.light % 3];
    }
    if (id == "sound.toggle")
        return mute ? "Töne: aus" : "Töne: an";
    if (id == "leds.toggle")
        return s.leds ? "LED-Hinweise: an" : "LED-Hinweise: aus";
    if (id == "radio.mode")
        return s.radioMode == RADIO_KIRA ? "Zu Meshtastic wechseln" : "Zu Kira-Funk wechseln";
    if (id == "wifi.toggle")
        return config.network.wifi_enabled ? "WLAN ausschalten" : "WLAN einschalten";
    if (id == "bt.toggle")
        return config.bluetooth.enabled && !config.network.wifi_enabled ? "Bluetooth ausschalten" : "Bluetooth einschalten";
    if (id == "screen.off")
        return "Bildschirm aus";
    if (id == "home")
        return "Zur Startseite";
    if (id == "map.follow") {
        static const char *const F[] = {"Karte folgt: immer", "Karte folgt: am Rand", "Karte folgt: nie"};
        return F[ThinkKira::settings().mapFollow % 3];
    }
    if (id == "map.rotate")
        return mapCourseUp ? "Ausrichtung: Norden oben" : "Ausrichtung: Laufrichtung";
    if (id == "nav.track")
        return kiraNav && kiraNav->tracking() ? "Track stoppen" : "Track starten";
    if (id == "sos")
        return "SOS auslösen";
    if (id == "sys.update") {
        const ThinkKira::UpdateInfo &u = ThinkKira::updateInfo();
        return u.state == ThinkKira::UpdState::AVAILABLE ? "Update " + u.latest + " installieren" : std::string("Update suchen");
    }
    if (id == "nav.route")
        return kiraNav && kiraNav->routeIndex() >= 0 ? "Route beenden" : "Route …";
    if (id == "nav.pause")
        return kiraNav && kiraNav->paused() ? "Navigation fortsetzen" : "Navigation pausieren";
    if (id == "nav.stop")
        return "Navigation stoppen";
    if (id == "nav.towp")
        return "Wegpunkt …";
    if (id == "nav.tonode")
        return "Knoten …";
    if (id == "page.nav")
        return "Zur Navigation";
    if (id == "page.map")
        return "Zur Karte";
    if (id == "page.compass")
        return "Zum Kompass";
    if (id == "display.refresh") {
        static const char *const R[] = {"Auffrischen: aus", "Auffrischen: selten", "Auffrischen: normal", "Auffrischen: oft"};
        return R[s.refresh % 4];
    }
    if (id == "display.saver") {
        uint32_t m = ThinkKira::saverMinutes(s.saver);
        return m ? "Bildschirmschoner: " + std::to_string(m) + " min" : "Bildschirmschoner: aus";
    }
    if (id == "display.clean")
        return "Bildschirm jetzt auffrischen";
    if (id == "display.saverstyle")
        return std::string("Schoner: ") + ThinkKira::saverChoiceName(ThinkKira::saverChoice(s.saverStyle, s.saverLogo));
    if (id == "display.saverdemo")
        return "Bildschirmschoner zeigen";
    if (id == "display.saverlogo")
        return (s.saverLogo & 0x10) ? "Schoner dunkel" : "Schoner hell";
    if (id == "sys.lang")
        return "Sprache: Deutsch";
    if (id == "live.toggle")
        return ThinkKira::settings().liveOn ? "Live-Standort: an" : "Live-Standort: aus"; // Englisch: „Language: English“ (Übersetzungstabelle)
    if (id == "sensor.toggle")
        return moduleConfig.telemetry.environment_measurement_enabled ? "Umweltsensor aus (Neustart)" : "Umweltsensor an (Neustart)";
    return id;
}

// Führt eine Aktion aus. true = im Menü bleiben (Schalter), false = Menü wurde geschlossen/gewechselt.
bool Shell::runAction(const std::string &id)
{
    ThinkKira::Settings &s = ThinkKira::settings();
    auto phase = [this](const char *n) {
        toast(std::string("Kommt mit Phase ") + n);
        return true;
    };
    if (id == "pos.send") {
        bool ok = positionModule && positionModule->sendOurPosition();
        closeMenus();
        toast(ok ? "Position gesendet" : "Keine Position");
    } else if (id == "light.toggle") {
        s.light = (s.light == LIGHT_ALWAYS) ? LIGHT_ON_KEY : LIGHT_ALWAYS;
        saveSettings();
        setLight(s.light == LIGHT_ALWAYS);
        return true;
    } else if (id == "light.timeout") {
        s.lightOff = (s.lightOff + 1) % 6;
        saveSettings();
        lightActivity();
        return true;
    } else if (id == "light.onoff") {
        // aus ↔ wieder wie vorher (nach Neustart: immer an)
        static LightMode before = LIGHT_ALWAYS;
        if (s.light != LIGHT_OFF) {
            before = s.light;
            s.light = LIGHT_OFF;
        } else
            s.light = before;
        saveSettings();
        setLight(s.light == LIGHT_ALWAYS && !saverOn && !screenOff);
        return true;
    } else if (id == "light.cycle") {
        s.light = (LightMode)((s.light + 1) % 3);
        saveSettings();
        return true;
    } else if (id == "sound.toggle") {
        bool mute = config.device.buzzer_mode == meshtastic_Config_DeviceConfig_BuzzerMode_DISABLED;
        config.device.buzzer_mode =
            mute ? meshtastic_Config_DeviceConfig_BuzzerMode_ALL_ENABLED : meshtastic_Config_DeviceConfig_BuzzerMode_DISABLED;
        nodeDB->saveToDisk(SEGMENT_CONFIG);
        return true;
    } else if (id == "sys.lang") {
        setEnglish(!english());
        return true;
    } else if (id == "live.toggle") {
        s.liveOn = !s.liveOn;
        saveSettings();
        if (s.liveOn) {
            std::vector<std::string> l;
            if (!s.liveUrl[0])
                l.push_back("Webhook-Adresse fehlt: im Konfigurator unter GPS → Live-Standort eintragen.");
            if (!config.network.wifi_enabled)
                l.push_back("WLAN ist aus: im Konfigurator einschalten. Unterwegs z. B. Handy-Hotspot.");
            char b[48];
            snprintf(b, sizeof(b), "Sendet alle %u s per WLAN.", (unsigned)s.liveEvery);
            l.push_back(b);
            closeMenus();
            showInfo("Live-Standort an", l);
            return false;
        }
        return true;
    } else if (id == "leds.toggle") {
        s.leds = !s.leds;
        saveSettings();
        return true;
    } else if (id == "screen.off") {
        closeMenus();
        screenOff = true;
        setLight(false);
        redraw(true);
    } else if (id == "msg.reply") {
        if (!kiraMessages || !kiraMessages->count()) {
            toast("Keine Nachricht zum Antworten");
            return true;
        }
        const KiraMessage &last = kiraMessages->get(0);
        uint32_t to = last.outgoing ? last.to : (last.to == NODENUM_BROADCAST ? NODENUM_BROADCAST : last.from);
        pushMenu(menuQuickReplies(to, last.channel, "Antwort an " + nodeName(to)));
    } else if (id == "msg.new") {
        pushMenu(menuQuickReplies(NODENUM_BROADCAST, 0, "An alle"));
    } else if (id == "msg.chats") {
        std::vector<std::string> lines;
        for (int i = 0; kiraMessages && i < kiraMessages->count(); i++) {
            const KiraMessage &k = kiraMessages->get(i);
            lines.push_back((k.outgoing ? "Ich > " + nodeName(k.to) : nodeName(k.from)) + ": " + parse(k.text));
        }
        if (lines.empty())
            lines.push_back("Keine Nachrichten");
        showInfo("Alle Chats", lines);
    } else if (id == "msg.clear") {
        if (kiraMessages)
            kiraMessages->clear();
        closeMenus();
        toast("Nachrichten gelöscht");
    } else if (id == "nav.goto") {
        pushMenu(menuTargets());
    } else if (id == "nav.towp") {
        pushMenu(menuWaypoints(false));
    } else if (id == "nav.tonode") {
        pushMenu(menuNodeList());
    } else if (id == "nav.pause") {
        if (kiraNav)
            kiraNav->setPaused(!kiraNav->paused());
        closeMenus();
        toast(kiraNav && kiraNav->paused() ? "Navigation pausiert" : "Navigation läuft weiter");
    } else if (id == "page.nav" || id == "page.map" || id == "page.compass") {
        closeMenus();
        page = id == "page.nav" ? P_NAV : id == "page.map" ? P_MAP : P_COMPASS;
        redraw(true);
    } else if (id == "nav.wpsave") {
        std::string name;
        bool ok = kiraNav && kiraNav->addHere(name);
        closeMenus();
        toast(ok ? "Gespeichert als " + name : "Keine GPS-Position");
    } else if (id == "nav.track") {
        if (!kiraNav)
            return true;
        kiraNav->setTracking(!kiraNav->tracking());
        closeMenus();
        toast(kiraNav->tracking() ? "Track läuft" : "Track gestoppt (" + std::to_string(kiraNav->trackPoints()) + " Punkte)");
    } else if (id == "nav.route") {
        if (!kiraNav)
            return true;
        closeMenus();
        if (kiraNav->routeIndex() >= 0) {
            kiraNav->clearTarget();
            toast("Route beendet");
        } else if (kiraNav->routes().empty()) {
            toast("Keine Route geplant");
        } else if (kiraNav->routes().size() == 1) {
            startRouteNo(0);
        } else {
            Menu m{"Route wählen", {}};
            const auto &r = kiraNav->routes();
            for (size_t i = 0; i < r.size(); i++)
                m.items.push_back({std::string(r[i].name) + "  " + std::to_string(r[i].pts.size()) + " P.",
                                   [this, i]() { startRouteNo(i); }});
            pushMenu(m);
        }
    } else if (id == "nav.stop") {
        if (kiraNav)
            kiraNav->clearTarget();
        closeMenus();
        toast("Navigation beendet");
    } else if (id == "wp.manage") {
        pushMenu(menuWaypoints(true));
    } else if (id == "track.manage") {
        pushMenu(menuTracks());
    } else if (id == "track.clear") {
        if (kiraNav)
            kiraNav->clearTrack();
        closeMenus();
        toast("Track gelöscht");
    } else if (id == "map.offline") {
        KiraMapFile &mf = mapFile();
        if (!mf.available())
            showInfo("Offline-Karte", {"Keine Karte im Gerät.", "Hochladen: Konfigurator → ThinkKira → Offline-Karte."});
        else {
            const MapHeader &h = mf.header();
            char b[64];
            std::vector<std::string> l;
            snprintf(b, sizeof(b), "%u KB, Detailstufe %u", (unsigned)(mf.fileSize() / 1024), (unsigned)h.level);
            l.push_back(b);
            snprintf(b, sizeof(b), "%.2f–%.2f N", h.latMin * 1e-7, h.latMax * 1e-7);
            l.push_back(parse(b));
            snprintf(b, sizeof(b), "%.2f–%.2f O", h.lonMin * 1e-7, h.lonMax * 1e-7);
            l.push_back(parse(b));
            l.push_back(parse("© OpenStreetMap-Mitwirkende"));
            showInfo("Offline-Karte", l);
        }
    } else if (id == "map.zoomin" || id == "map.zoomout") {
        if (id == "map.zoomin" && mapZoom > 0)
            mapZoom--;
        else if (id == "map.zoomout" && mapZoom < MAP_ZOOMS - 1)
            mapZoom++;
        closeMenus();
    } else if (id == "map.move") {
        if (!mapFree)
            mapCenterHere();
        mapFree = mapPan = true;
        closeMenus();
    } else if (id == "map.center") {
        mapFree = mapPan = false;
        closeMenus();
    } else if (id == "map.follow") {
        s.mapFollow = (s.mapFollow + 1) % 3;
        saveSettings();
        mapCenterHere();
        return true;
    } else if (id == "map.rotate") {
        mapCourseUp = !mapCourseUp;
        closeMenus();
        toast(mapCourseUp ? "Karte: in Laufrichtung" : "Karte: Norden oben");
    } else if (id == "map.wphere" || id == "map.gohere") {
        int32_t la, lo;
        if (!mapCenter(la, lo)) {
            toast("Keine Kartenmitte");
            return true;
        }
        if (id == "map.wphere") {
            char n[20];
            snprintf(n, sizeof(n), "Karte %02u", (unsigned)(kiraNav ? kiraNav->waypoints().size() + 1 : 1));
            bool ok = kiraNav && kiraNav->addWaypoint(n, la, lo, getValidTime(RTCQualityDevice));
            closeMenus();
            toast(ok ? std::string("Gespeichert als ") + n : "Speichern nicht möglich");
        } else if (kiraNav) {
            Target t;
            t.kind = TARGET_POINT;
            strncpy(t.name, "Kartenpunkt", sizeof(t.name) - 1);
            t.lat = la;
            t.lon = lo;
            kiraNav->setTarget(t);
            mapPan = false;
            closeMenus();
            toast("Navigation zur Kartenmitte");
        }
    } else if (id == "wifi") {
        // WLAN-Zustand und Adresse für „Per WLAN verbinden“ im Konfigurator
        std::vector<std::string> l;
#if HAS_WIFI
        if (!config.network.wifi_enabled) {
            l = {"WLAN ist aus.", "Einschalten: Einstellungen → Verbindungen → WLAN an"};
        } else if (WiFi.status() == WL_CONNECTED) {
            l = {"Verbunden mit", std::string(config.network.wifi_ssid), "Adresse:", std::string(WiFi.localIP().toString().c_str()),
                 "Im Konfigurator: Per WLAN verbinden"};
        } else {
            l = {"WLAN an, aber nicht verbunden.", std::string("Netz: ") + config.network.wifi_ssid};
        }
#else
        l = {"Dieses Gerät hat kein WLAN."};
#endif
        showInfo("WLAN & Web", l);
    } else if (id == "nodes.list") {
        pushMenu(menuNodeList());
    } else if (id == "ping") {
        bool ok = kiraModule && kiraModule->sendPing();
        closeMenus();
        toast(ok ? "Ping gesendet" : "Ping nicht möglich");
    } else if (id == "radio.mode") {
        bool kira = s.radioMode == RADIO_KIRA;
        s.radioMode = kira ? RADIO_MESHTASTIC : RADIO_KIRA;
        saveSettings();
        showInfo("Funkmodus", {kira ? "Meshtastic" : "Kira-Funk", "Neustart …"});
        rebootAtMsec = millis() + 2000;
    } else if (id == "radio.stats") {
        RadioCounters c = radioCounters();
        char b[48];
        std::vector<std::string> l;
        l.push_back(radioModeName(s.radioMode));
        snprintf(b, sizeof(b), "RX %lu, Fehler %lu", (unsigned long)c.rxGood, (unsigned long)c.rxBad);
        l.push_back(b);
        snprintf(b, sizeof(b), "TX %lu, weiter %lu", (unsigned long)c.txGood, (unsigned long)c.txRelay);
        l.push_back(b);
        const RadioStats &rs = radioStats();
        if (rs.heard[0].atMs) {
            snprintf(b, sizeof(b), "Zuletzt %d dBm / %.1f dB", rs.heard[0].rssi, rs.heard[0].snr);
            l.push_back(b);
        }
        snprintf(b, sizeof(b), "Reichweite: %lu/%lu", (unsigned long)rs.pongsReceived, (unsigned long)rs.pingsSent);
        l.push_back(b);
        showInfo("Funk-Statistik", l);
    } else if (id == "pages") {
        Menu a{"Seiten ein/aus", {}};
        for (int p : {(int)P_START, (int)P_MSG, (int)P_NAV, (int)P_COMPASS, (int)P_MAP, (int)P_NODES}) {
            auto label = [p]() {
                return std::string(PAGE_NAMES[p]) + ((ThinkKira::settings().pages & (1 << p)) ? ": an" : ": aus");
            };
            int idx = (int)a.items.size();
            a.items.push_back({label(), [this, p, idx, label]() {
                                   ThinkKira::settings().pages ^= (1 << p);
                                   saveSettings();
                                   stack.back().items[idx].label = label();
                               }});
        }
        pushMenu(a);
    } else if (id == "bt.toggle") {
        bool bt = config.bluetooth.enabled && !config.network.wifi_enabled; // mit WLAN läuft Bluetooth nicht
        config.bluetooth.enabled = !bt;
        std::vector<std::string> l = {bt ? "Bluetooth wird ausgeschaltet" : "Bluetooth wird eingeschaltet"};
        if (!bt && config.network.wifi_enabled) { // Bluetooth und WLAN gehen nicht gleichzeitig
            config.network.wifi_enabled = false;
            l.push_back("WLAN wird ausgeschaltet");
        }
        nodeDB->saveToDisk(SEGMENT_CONFIG);
        l.push_back("Neustart …");
        showInfo("Bluetooth", l);
        rebootAtMsec = millis() + 2000;
    } else if (id == "wifi.toggle") {
#if HAS_WIFI
        // Wie im Meshtastic-Menü: WLAN an schaltet Bluetooth aus (geht nicht gleichzeitig), WLAN aus wieder an –
        // außer das Energieprofil will Bluetooth aus (Tour, Maximal sparen). Bis 0.8.20 blieb Bluetooth in der
        // Einstellung an (Anzeige „Bluetooth: an“, lief aber nicht), und ohne eingestelltes WLAN startete WLAN nie.
        const bool on = config.network.wifi_enabled;
        if (!on && !ThinkKira::wifiUseSaved()) {
            showInfo("WLAN", {"Kein WLAN eingerichtet.", "Im Konfigurator unter WLAN eintragen."});
        } else {
            config.network.wifi_enabled = !on;
            std::vector<std::string> l = {on ? "WLAN wird ausgeschaltet" : "WLAN wird eingeschaltet"};
            if (!on && config.bluetooth.enabled) {
                config.bluetooth.enabled = false;
                l.push_back("Bluetooth wird ausgeschaltet");
            } else if (on && !config.bluetooth.enabled && ThinkKira::profileBluetooth()) {
                config.bluetooth.enabled = true;
                l.push_back("Bluetooth wird eingeschaltet");
            }
            nodeDB->saveToDisk(SEGMENT_CONFIG);
            l.push_back("Neustart …");
            showInfo("WLAN", l);
            rebootAtMsec = millis() + 2000;
        }
#else
        showInfo("WLAN", {"Dieses Gerät hat kein WLAN."});
#endif
    } else if (id == "sys.info") {
        SystemInfo i;
        collectSystemInfo(i);
        char b[48];
        std::vector<std::string> l;
        l.push_back("ThinkKira " THINKKIRA_VERSION);
        l.push_back(std::string("GPS: ") + gpsVersionText(i.gpsV2));
        snprintf(b, sizeof(b), "Flash %u MB, frei %u KB", (unsigned)(i.flashPhysical >> 20), (unsigned)((i.appSlot - i.appUsed) / 1024));
        l.push_back(b);
        snprintf(b, sizeof(b), "Speicher %u/%u KB", (unsigned)(i.fsUsed / 1024), (unsigned)(i.fsTotal / 1024));
        l.push_back(b);
        l.push_back(hexifyNodeNum(nodeDB->getNodeNum()));
        l.push_back(parse("Karten © OpenStreetMap"));
        showInfo("Info", l);
    } else if (id == "display.refresh") {
        s.refresh = (s.refresh + 1) % 4;
        saveSettings();
        applyRefresh();
        return true;
    } else if (id == "display.saver") {
        s.saver = (s.saver + 1) % 5;
        saveSettings();
        return true;
    } else if (id == "display.saverstyle") {
        // eine Liste für alles: Uhr, Logo (+ Uhr / Datum / Name), Bild, Bild + Uhr, Infos, Text
        ThinkKira::saverFromChoice(ThinkKira::saverChoice(s.saverStyle, s.saverLogo) + 1, s.saverStyle, s.saverLogo);
        saveSettings();
        return true;
    } else if (id == "display.saverlogo") {
        s.saverLogo ^= 0x10; // hell ↔ dunkel
        saveSettings();
        return true;
    } else if (id == "display.saverdemo") {
        closeMenus();
        saverOn = true;
        redraw();
    } else if (id == "display.clean") {
        closeMenus();
        forceFull = true;
        redraw(true);
    } else if (id == "alarm.list") {
        showAlarmMenu(0);
    } else if (id == "sensor.toggle") {
        auto &t = moduleConfig.telemetry;
        bool on = !t.environment_measurement_enabled;
        moduleConfig.has_telemetry = true;
        t.environment_measurement_enabled = on;
        t.environment_screen_enabled = on;
        nodeDB->saveToDisk(SEGMENT_MODULECONFIG);
        closeMenus();
        showInfo("Umweltsensor", {on ? "Ein: BME280 & Co. am I2C" : "Aus", "Neustart …"});
        rebootAtMsec = millis() + 2500;
    } else if (id == "power.profile") {
        showProfileMenu();
    } else if (id == "sys.time") {
        showTimeMenu(0);
    } else if (id == "sys.update") {
        if (ThinkKira::updateInfo().state != ThinkKira::UpdState::AVAILABLE)
            ThinkKira::updateCheckNow();
        showUpdateMenu();
    } else if (id == "sys.reboot") {
        showInfo("Neustart", {"Neustart …"});
        rebootAtMsec = millis() + 1500;
    } else if (id == "sys.off") {
        showInfo("Ausschalten", {"ThinkKira wird", "ausgeschaltet …"});
        shutdownAtMsec = millis() + 1500;
    } else if (id == "home") {
        goHome();
    } else if (id == "sos") {
        startSos();
    } else
        toast("Unbekannte Aktion");
    return false;
}

Shell::Menu Shell::menuQuickReplies(uint32_t to, uint8_t channel, const std::string &title)
{
    Menu m{title, {}};
    std::string all = ThinkKira::settings().replies;
    size_t a = 0;
    while (a <= all.size()) {
        size_t b = all.find(';', a);
        if (b == std::string::npos)
            b = all.size();
        std::string t = all.substr(a, b - a);
        a = b + 1;
        if (t.empty())
            continue;
        m.items.push_back({t, [this, t, to, channel]() {
                               bool ok = kiraMessages && kiraMessages->send(t.c_str(), to, channel);
                               closeMenus();
                               toast(ok ? "Gesendet" : "Senden fehlgeschlagen");
                           }});
    }
    return m;
}

// Wegpunkte, nächste zuerst. manage = Verwalten-Menü statt direkt als Ziel
void Shell::startRouteNo(size_t no)
{
    closeMenus();
    if (!kiraNav || no >= kiraNav->routes().size() || !kiraNav->startRoute(no)) {
        toast("Route leer");
        return;
    }
    page = P_NAV;
    toast(std::string(kiraNav->routes()[no].name) + ": " + std::to_string(kiraNav->routes()[no].pts.size()) + " Punkte");
}

// Tracks verwalten: Liste (neuester oben), Auswahl → „Track löschen“, danach zurück in die Liste
Shell::Menu Shell::menuTracks()
{
    Menu m{"Tracks", {}};
    if (!kiraNav)
        return m;
    const auto &t = kiraNav->tracks();
    for (size_t k = t.size(); k-- > 0;) {
        char b[48];
        uint16_t id = t[k].id;
        if (t[k].start) {
            time_t tt = t[k].start;
            struct tm lt;
            gmtime_r(&tt, &lt); // schon Ortszeit
            snprintf(b, sizeof(b), "%02d.%02d. %s  %lu P.", lt.tm_mday, lt.tm_mon + 1, formatClock(lt.tm_hour, lt.tm_min).c_str(),
                     (unsigned long)t[k].points);
        } else
            snprintf(b, sizeof(b), "Track %u  %lu P.", (unsigned)id, (unsigned long)t[k].points);
        std::string label = std::string(kiraNav->runningTrack() == id ? "\xe2\x97\x8f " : "") + b; // ● = läuft
        m.items.push_back({label, [this, id, label]() {
                               Menu a{label, {}};
                               a.items.push_back({"Track löschen", [this, id]() {
                                                      kiraNav->deleteTrack(id);
                                                      stack.pop_back(); // Auswahl zu
                                                      if (!stack.empty())
                                                          stack.back() = menuTracks(); // Liste neu
                                                      toast("Track gelöscht");
                                                  }});
                               pushMenu(a);
                           }});
    }
    if (m.items.empty())
        m.items.push_back({"Noch keine Tracks", nullptr});
    return m;
}

Shell::Menu Shell::menuWaypoints(bool manage)
{
    Menu m{manage ? "Wegpunkte" : "Ziel: Wegpunkt", {}};
    if (!kiraNav)
        return m;
    const auto &w = kiraNav->waypoints();
    const NavInfo &n = kiraNav->info();
    for (size_t i : kiraNav->waypointsByDistance()) {
        std::string label = w[i].name;
        if (n.havePos)
            label += "  " + formatDistance(GeoCoord::latLongToMeter(localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7,
                                                                   w[i].lat * 1e-7, w[i].lon * 1e-7));
        std::string name = w[i].name;
        m.items.push_back({label, [this, i, manage, name]() {
                               if (!manage) {
                                   targetWaypoint(i);
                                   return;
                               }
                               Menu a{name, {}};
                               a.items.push_back({"Als Ziel", [this, i]() { targetWaypoint(i); }});
                               a.items.push_back({"Ins Mesh senden", [this, i]() {
                                                      bool ok = kiraNav->sendWaypointToMesh(i);
                                                      closeMenus();
                                                      toast(ok ? "Wegpunkt gesendet" : "Senden nicht möglich");
                                                  }});
                               a.items.push_back({"Löschen", [this, i]() {
                                                      kiraNav->removeWaypoint(i);
                                                      closeMenus();
                                                      toast("Wegpunkt gelöscht");
                                                  }});
                               pushMenu(a);
                           }});
    }
    if (m.items.empty())
        m.items.push_back({"Noch keine Wegpunkte", nullptr});
    return m;
}

void Shell::targetWaypoint(size_t i)
{
    const auto &w = kiraNav->waypoints();
    if (i >= w.size())
        return;
    Target t;
    t.kind = TARGET_POINT;
    strncpy(t.name, w[i].name, sizeof(t.name) - 1);
    t.lat = w[i].lat;
    t.lon = w[i].lon;
    kiraNav->setTarget(t);
    stack.clear();
    page = P_NAV;
    redraw();
}

Shell::Menu Shell::menuTargets()
{
    Menu m{"Navigieren zu …", {}};
    m.items.push_back({"Wegpunkt …", [this]() { pushMenu(menuWaypoints(false)); }});
    m.items.push_back({"Knoten …", [this]() { pushMenu(menuNodeList()); }});
    m.items.push_back({actionLabel("nav.route"), [this]() { runAction("nav.route"); }});
    return m;
}

Shell::Menu Shell::menuNodeList()
{
    Menu m{"Knoten wählen", {}};
    // zuerst Geräte von der Live-Seite (per WLAN, Ziel folgt ihrer Position)
    ThinkKira::LiveDev ld[ThinkKira::LIVE_DEV_MAX];
    int ln = ThinkKira::liveDevices(ld, ThinkKira::LIVE_DEV_MAX);
    for (int i = 0; i < ln; i++) {
        uint32_t id = ld[i].id;
        std::string name = ld[i].name;
        m.items.push_back({(ld[i].sos ? "SOS Live: " : "Live: ") + name, [this, id, name]() { navToLive(id, name); }});
    }
    std::vector<meshtastic_NodeInfoLite *> list;
    for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
        meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
        if (n && n->num != nodeDB->getNodeNum())
            list.push_back(n);
    }
    std::sort(list.begin(), list.end(), [](auto *a, auto *b) { return a->last_heard > b->last_heard; });
    for (size_t i = 0; i < list.size() && i < 20; i++) {
        uint32_t num = list[i]->num;
        m.items.push_back({nodeName(num), [this, num]() { pushMenu(menuNode(num)); }});
    }
    if (m.items.empty())
        m.items.push_back({"Noch keine Knoten", nullptr});
    return m;
}

Shell::Menu Shell::menuNode(uint32_t num)
{
    Menu m{nodeName(num), {}};
    m.items.push_back({"Nachricht senden", [this, num]() { pushMenu(menuQuickReplies(num, 0, "An " + nodeName(num))); }});
    bool fav = nodeDB->isFavorite(num);
    m.items.push_back({fav ? "Kein Favorit mehr" : "Als Favorit", [this, num, fav]() {
                           nodeDB->set_favorite(!fav, num);
                           closeMenus();
                           toast(fav ? "Favorit entfernt" : "Favorit gesetzt");
                       }});
    m.items.push_back({"Signal-Info", [this, num]() {
                           meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(num);
                           std::vector<std::string> l;
                           char b[48];
                           l.push_back(hexifyNodeNum(num));
                           if (n) {
                               snprintf(b, sizeof(b), "SNR: %.1f dB", n->snr);
                               l.push_back(b);
                               if (n->has_hops_away) {
                                   snprintf(b, sizeof(b), "Sprünge: %u", (unsigned)n->hops_away);
                                   l.push_back(b);
                               }
                               uint32_t now = getValidTime(RTCQualityDevice);
                               if (n->last_heard && now > n->last_heard)
                                   l.push_back("Zuletzt: vor " + ago((now - n->last_heard) * 1000));
                           }
                           meshtastic_PositionLite p;
                           if (nodeDB->copyNodePosition(num, p) && (localPosition.latitude_i || localPosition.longitude_i)) {
                               float d = GeoCoord::latLongToMeter(localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7,
                                                                  p.latitude_i * 1e-7, p.longitude_i * 1e-7);
                               l.push_back("Entfernung: " + localizeDistance((uint32_t)d));
                           }
                           showInfo("Signal-Info", l);
                       }});
    m.items.push_back({"Als Ziel", [this, num]() {
                           Target t;
                           t.kind = TARGET_NODE;
                           t.node = num;
                           strncpy(t.name, nodeName(num).c_str(), sizeof(t.name) - 1);
                           meshtastic_PositionLite p;
                           if (nodeDB->copyNodePosition(num, p)) {
                               t.lat = p.latitude_i;
                               t.lon = p.longitude_i;
                           }
                           if (!kiraNav || (!t.lat && !t.lon)) {
                               toast("Knoten hat keine Position");
                               return;
                           }
                           kiraNav->setTarget(t);
                           stack.clear();
                           page = P_NAV;
                           redraw();
                       }});
    return m;
}

// ---------------------------------------------------------------- Zeichnen

// Zustand der Statussymbole
static bool gpsOn() { return config.position.gps_mode == meshtastic_Config_PositionConfig_GpsMode_ENABLED; }
static bool gpsFix() { return gpsStatus && gpsStatus->getHasLock(); }
// GPS-Zustand als Text: Fix, sucht (Empfänger wach) oder Pause bis zur nächsten Suche
static std::string gpsStateText()
{
    char b[48];
    if (gpsFix()) {
        snprintf(b, sizeof(b), "GPS: Fix, %u Sat.", (unsigned)gpsStatus->getNumSatellites());
        return b;
    }
    if (!gpsOn() || !gpsStatus || !gpsStatus->getIsConnected())
        return "GPS: aus";
    if (ThinkKira::gpsSearching())
        return "GPS: sucht …";
    const uint32_t min = (ThinkKira::gpsNextSearchMs() + 59999) / 60000;
    if (!min)
        return "GPS: sucht …";
    snprintf(b, sizeof(b), "GPS: Pause, Suche in %u min", (unsigned)min);
    return b;
}
static bool wifiOn() { return config.network.wifi_enabled; }
static bool wifiConnected()
{
#if HAS_WIFI
    return wifiOn() && WiFi.status() == WL_CONNECTED;
#else
    return false;
#endif
}
static bool btConnected() { return nimbleBluetooth && nimbleBluetooth->isConnected(); }

uint32_t Shell::barSig()
{
    const char *b = ThinkKira::settings().bar;
    uint32_t sig = 0;
    if (strchr(b, 'c'))
        sig ^= getValidTime(RTCQualityDevice, true) / 60;
    // Akku und GPS schwanken (Messrauschen, Fix kommt und geht): erst bei deutlicher bzw. stabiler Änderung neu zeichnen
    static int battShown = -100;
    if (powerStatus && (strchr(b, 'b') || strchr(b, 'B'))) {
        int pct = ThinkKira::batteryShown();
        if (abs(pct - battShown) >= 4 || (pct == 100 && battShown != 100))
            battShown = pct;
        sig ^= ((uint32_t)(battShown & 0x7F) << 20) ^ ((uint32_t)powerStatus->getHasUSB() << 27);
    }
    static bool fixShown = false;
    static uint32_t fixSince = 0;
    bool fix = gpsFix();
    if (fix == fixShown)
        fixSince = millis();
    else if (millis() - fixSince > 15000)
        fixShown = fix;
    sig ^= ((uint32_t)fixShown << 28) ^ ((uint32_t)wifiConnected() << 29) ^ ((uint32_t)btConnected() << 30) ^
           ((uint32_t)ThinkKira::liveActive() << 31);
    if (strchr(b, 'k'))
        sig ^= (uint32_t)nodeDB->getNumOnlineMeshNodes() << 12;
    if (strchr(b, 'm') && kiraMessages)
        sig ^= (uint32_t)kiraMessages->unread() << 16;
    return sig;
}

// Zeichnet einen Baustein der Statuszeile; x ist die linke (oder bei fromRight die rechte) Kante. Gibt die Breite zurück.
int16_t Shell::drawBarItem(char c, int16_t x, bool fromRight, const std::string &title, int16_t h)
{
    const int16_t cy = h / 2; // Mitte der Zeile
    auto text = [&](const std::string &t) -> int16_t {
        std::string p = parse(t);
        int16_t w = getTextWidth(p);
        printAt(fromRight ? x - w : x, 2, p);
        return w;
    };
    auto L = [&](int16_t w) { return fromRight ? x - w : x; }; // linke Kante eines Symbols der Breite w
    char b[24];
    switch (c) {
    case 'n':
        return text(title);
    case 'f':
        return text("ThinkKira");
    case 'c':
        return getValidTime(RTCQualityDevice) ? text(getTimeString()) : 0;
    case 'b':
        if (!powerStatus)
            return 0;
        snprintf(b, sizeof(b), "%u%%", ThinkKira::batteryShown());
        return text(b);
    case 'B': { // Akku-Symbol, gefüllt nach Ladestand; Blitz-Strich bei USB
        if (!powerStatus)
            return 0;
        const int16_t w = 16, hh = 8, l = L(w), t = cy - hh / 2;
        drawRect(l, t, w - 2, hh, BLACK);
        fillRect(l + w - 2, t + 2, 2, hh - 4, BLACK);
        int fill = (w - 6) * ThinkKira::batteryShown() / 100;
        fillRect(l + 2, t + 2, fill, hh - 4, BLACK);
        if (powerStatus->getHasUSB()) // weißer Strich als „lädt“-Zeichen
            drawLine(l + 4, t + hh - 2, l + w - 7, t + 1, fill > 6 ? WHITE : BLACK);
        return w;
    }
    case 'g': { // GPS: Stecknadel; voll = Position, hohl = sucht
        if (!gpsOn())
            return 0;
        const int16_t w = 7, l = L(w), t = cy - 5;
        if (gpsFix()) {
            fillCircle(l + 3, t + 3, 3, BLACK);
            fillTriangle(l, t + 4, l + 6, t + 4, l + 3, t + 10, BLACK);
            drawPixel(l + 3, t + 3, WHITE);
        } else {
            drawCircle(l + 3, t + 3, 3, BLACK);
            drawLine(l + 1, t + 5, l + 3, t + 10, BLACK);
            drawLine(l + 5, t + 5, l + 3, t + 10, BLACK);
        }
        return w;
    }
    case 'w': { // WLAN: drei Balken, nur sichtbar wenn verbunden
        if (!wifiConnected())
            return 0;
        const int16_t w = 10, l = L(w), base = cy + 5;
        for (int i = 0; i < 3; i++) {
            int16_t bh = 4 + 3 * i;
            fillRect(l + i * 4, base - bh, 2, bh, BLACK);
        }
        return w;
    }
    case 'l': { // Bluetooth-Rune, nur sichtbar wenn ein Gerät (App, Webseite) verbunden ist
        if (!btConnected())
            return 0;
        const int16_t w = 7, l = L(w), t = cy - 5, m = l + 3;
        drawLine(m, t, m, t + 10, BLACK);
        drawLine(m, t, m + 3, t + 3, BLACK);
        drawLine(m + 3, t + 3, l, t + 7, BLACK);
        drawLine(m, t + 10, m + 3, t + 7, BLACK);
        drawLine(m + 3, t + 7, l, t + 3, BLACK);
        return w;
    }
    case 'k': {
        snprintf(b, sizeof(b), "%uK", (unsigned)nodeDB->getNumOnlineMeshNodes());
        return text(b);
    }
    case 'm': { // Brief mit Anzahl, nur wenn ungelesen
        int u = kiraMessages ? kiraMessages->unread() : 0;
        if (!u)
            return 0;
        snprintf(b, sizeof(b), "%d", u);
        std::string t = parse(b);
        const int16_t ew = 10, tw = getTextWidth(t), w = ew + 2 + tw, l = L(w), et = cy - 4;
        drawRect(l, et, ew, 8, BLACK);
        drawLine(l, et, l + ew / 2, et + 4, BLACK);
        drawLine(l + ew - 1, et, l + ew / 2, et + 4, BLACK);
        printAt(l + ew + 2, 2, t);
        return w;
    }
    case 'r':
        return text(ThinkKira::settings().radioMode == ThinkKira::RADIO_KIRA ? "K" : "M");
    case 'v': { // Live-Standort an: Punkt im Ring (ab 0.8.7)
        if (!ThinkKira::liveActive())
            return 0;
        const int16_t w = 9, l = L(w), t = cy - 4;
        drawCircle(l + 4, t + 4, 4, BLACK);
        fillCircle(l + 4, t + 4, 2, BLACK);
        return w;
    }
    }
    return 0;
}

void Shell::drawTopBar(const std::string &title)
{
    setFont(fontSmall);
    const int16_t h = fontSmall.lineHeight() + 4;
    const char *bar = ThinkKira::settings().bar;
    const char *sep = strchr(bar, '|');
    std::string left(bar, sep ? sep - bar : strlen(bar)), right(sep ? sep + 1 : "");
    int16_t x = 2;
    for (char c : left) {
        int16_t w = drawBarItem(c, x, false, title, h);
        if (w)
            x += w + 4;
    }
    int16_t r = width() - 2;
    for (auto it = right.rbegin(); it != right.rend(); ++it) {
        int16_t w = drawBarItem(*it, r, true, title, h);
        if (w)
            r -= w + 4;
    }
    lastBarSig = barSig();
    drawLine(0, h, width() - 1, h, BLACK);
}

void Shell::drawPageDots()
{
    uint8_t mask = ThinkKira::settings().pages | 0x20;
    int count = 0;
    for (int p = 0; p < P_COUNT; p++)
        if (mask & (1 << p))
            count++;
    const int16_t gap = 12, r = 3, y = height() - 6;
    int16_t x = width() / 2 - (count - 1) * gap / 2;
    const char *o = ThinkKira::settings().order;
    for (int i = 0; i < P_COUNT; i++) {
        int p = o[i] - '0';
        if (!(mask & (1 << p)))
            continue;
        if (p == page)
            fillCircle(x, y, r, BLACK);
        else
            drawCircle(x, y, r, BLACK);
        x += gap;
    }
}

void Shell::onRender(bool)
{
    struct Crumb {
        Crumb(const char *w) { ThinkKira::diagCrumb(w); }
        ~Crumb() { ThinkKira::diagCrumb(""); }
    };
    static const char *const PAGE_CRUMB[] = {"Zeichnen Start", "Zeichnen Nachr.", "Zeichnen Nav", "Zeichnen Karte", "Zeichnen Knoten", "Zeichnen Einst.", "Zeichnen Kompass"};
    Crumb crumb(saverOn ? "Zeichnen Schoner" : !stack.empty() ? "Zeichnen Menue" : page < P_COUNT ? PAGE_CRUMB[page] : "Zeichnen");
    forceFull = false; // ein verlangtes volles Auffrischen ist mit diesem Bild erledigt
    if (saverOn) {
        // „Schoner dunkel“: alles hell auf schwarz (jede Zeichnung läuft über drawPixel)
        invertDraw = ThinkKira::settings().saverLogo & 0x10;
        if (invertDraw)
            fillRect(0, 0, width(), height(), WHITE);
        drawSaver();
        invertDraw = false;
        return;
    }
    if (screenOff) {
        drawOff();
        return;
    }
    if (sos != SOS_OFF) {
        drawSos();
        return;
    }
    if (infoOpen) {
        drawInfo();
        return;
    }
    if (!stack.empty()) {
        drawMenu(stack.back());
    } else {
        switch (page) {
        case P_START:
            drawStart();
            break;
        case P_MSG:
            drawMessages();
            break;
        case P_NAV:
            drawNav();
            break;
        case P_MAP:
            drawMap();
            break;
        case P_NODES:
            drawNodes();
            break;
        case P_COMPASS:
            drawCompass();
            break;
        default:
            drawSettings();
            break;
        }
        drawPageDots();
    }
    if (!toastText.empty()) {
        // Kurzmeldung: zu lange Texte umbrechen (Kasten wächst nach oben)
        setFont(fontMedium);
        const std::string t = parse(toastText);
        const uint16_t w = width() - 24;
        if (getTextWidth(t) <= w) {
            const int16_t h = fontMedium.lineHeight() + 8, y = height() - h - 14;
            fillRect(6, y, width() - 12, h, WHITE);
            drawRect(6, y, width() - 12, h, BLACK);
            printAt(width() / 2, y + h / 2, t, CENTER, MIDDLE);
        } else {
            const int16_t h = (int16_t)getWrappedTextHeight(12, w, t) + 8, y = height() - h - 14;
            fillRect(6, y, width() - 12, h, WHITE);
            drawRect(6, y, width() - 12, h, BLACK);
            printWrapped(12, y + 4, w, t);
        }
    }
}

// Akku-Laufzeit und Verbrauch als Text (Startseite, Einstellungsseite)
static std::string runtimeText()
{
    if (!powerStatus || !powerStatus->getHasBattery())
        return "";
    if (powerStatus->getHasUSB())
        return "Laufzeit: am USB";
    const int r = ThinkKira::batteryRate10();
    char b[40];
    if (r > 0) {
        const int h = ThinkKira::batteryShown() * 10 / r;
        if (h >= 48)
            snprintf(b, sizeof(b), "Reicht noch ~%d Tage", (h + 12) / 24);
        else
            snprintf(b, sizeof(b), "Reicht noch ~%d h", h);
        return b;
    }
    return r == 0 ? "Laufzeit: noch kein Abfall" : "Laufzeit: misst …";
}
static std::string rateText()
{
    if (!powerStatus || !powerStatus->getHasBattery() || powerStatus->getHasUSB())
        return "";
    const int r = ThinkKira::batteryRate10();
    char b[32];
    if (r < 0)
        return "Verbrauch: misst …";
    snprintf(b, sizeof(b), "Verbrauch %d,%d %%/h", r / 10, r % 10);
    return b;
}
static std::string connText()
{
    std::string ws = ThinkKira::wifiCurrent();
    if (ws.size())
        return "WLAN: " + ws;
    if (config.network.wifi_enabled)
        return "WLAN: nicht verbunden";
    if (btConnected())
        return "Bluetooth: verbunden";
    return config.bluetooth.enabled ? "Bluetooth: bereit" : "Verbindung: keine";
}
static std::string dateText()
{
    uint32_t t = getValidTime(RTCQualityDevice, true);
    if (!t)
        return "Datum unbekannt";
    time_t tt = t;
    struct tm lt;
    gmtime_r(&tt, &lt);
    static const char *const WD[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
    static const char *const WE[] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
    char b[32];
    snprintf(b, sizeof(b), "%s %02d.%02d.%04d", (ThinkKira::english() ? WE : WD)[lt.tm_wday], lt.tm_mday, lt.tm_mon + 1, lt.tm_year + 1900);
    return b;
}

void Shell::drawStart()
{
    drawTopBar("ThinkKira");
    int16_t y = fontSmall.lineHeight() + 10;
    const int16_t lh = fontMedium.lineHeight() + 3;
    char b[48];
    // Bausteine in der Reihenfolge aus dem Designer
    bool lastPos = false; // „letzte Position“ steht unten mittig, nach den anderen Bausteinen
    for (const char *w = ThinkKira::settings().start; *w && *w != '/' && y < height() - 16; w++) {
        setFont(fontMedium);
        switch (*w) {
        case 'l':
            lastPos = true;
            continue;
        case 'r':
            if (runtimeText().empty())
                continue;
            snprintf(b, sizeof(b), "%s", runtimeText().c_str());
            break;
        case 'v':
            if (rateText().empty())
                continue;
            snprintf(b, sizeof(b), "%s", rateText().c_str());
            break;
        case 'd':
            snprintf(b, sizeof(b), "%s", dateText().c_str());
            break;
        case 'h':
            if (!localPosition.altitude && !localPosition.latitude_i)
                continue;
            snprintf(b, sizeof(b), "Höhe: %s", formatAltitude(localPosition.altitude).c_str());
            break;
        case 'w':
            snprintf(b, sizeof(b), "%s", connText().c_str());
            break;
        case 'a':
            snprintf(b, sizeof(b), "Energie: %s", ThinkKira::profileName(ThinkKira::currentProfile()));
            break;
        case 'u':
            if (ThinkKira::updateInfo().state != ThinkKira::UpdState::AVAILABLE)
                continue;
            snprintf(b, sizeof(b), "Update %s verfügbar", ThinkKira::updateInfo().latest.c_str());
            break;
        case 'c': { // Uhr groß
            uint32_t t = getValidTime(RTCQualityDevice, true);
            setFont(fontLarge);
            if (t) {
                snprintf(b, sizeof(b), "%s", formatClock((t / 3600) % 24, (t / 60) % 60, false).c_str());
                printThick(width() / 2, y + fontLarge.lineHeight() / 2 + 4, b, 2, 2);
                y += fontLarge.lineHeight() + 12;
            } else {
                printAt(width() / 2, y, "--:--", CENTER);
                y += fontLarge.lineHeight() + 8;
            }
            continue;
        }
        case 'b':
            if (!powerStatus)
                continue;
            snprintf(b, sizeof(b), "Akku %u%%%s", ThinkKira::batteryShown(), powerStatus->getHasUSB() ? " (USB)" : "");
            break;
        case 'g':
            if (!gpsStatus)
                continue;
            snprintf(b, sizeof(b), "%s", gpsStateText().c_str());
            break;
        case 's': {
            const RadioStats &rs = radioStats();
            if (rs.heard[0].atMs)
                snprintf(b, sizeof(b), "Signal: %d dBm (vor %s)", rs.heard[0].rssi, ago(millis() - rs.heard[0].atMs).c_str());
            else
                snprintf(b, sizeof(b), "Signal: noch nichts gehört");
            break;
        }
        case 'k':
            snprintf(b, sizeof(b), "Knoten online: %u", (unsigned)nodeDB->getNumOnlineMeshNodes());
            break;
        case 'n': {
            int unread = kiraMessages ? kiraMessages->unread() : 0;
            snprintf(b, sizeof(b), unread ? "Ungelesen: %d" : "Keine neuen Nachrichten", unread);
            break;
        }
        case 'm':
            snprintf(b, sizeof(b), "Funk: %s", radioModeName(ThinkKira::settings().radioMode));
            break;
        case 't':
            if (!kiraNav || !kiraNav->info().haveTarget)
                continue;
            snprintf(b, sizeof(b), "Ziel %s: %s", kiraNav->target().name,
                     kiraNav->info().havePos ? formatDistance(kiraNav->info().distance).c_str() : "");
            break;
        case 'e': { // Umweltsensor (BME280 o. ä.), höchstens 1× pro Minute gelesen
#ifdef KIRA_SENSORS
            static uint32_t readAt = 0;
            static meshtastic_Telemetry env = meshtastic_Telemetry_init_zero;
            static bool envOk = false;
            if (environmentTelemetryModule && (!readAt || millis() - readAt > 60000)) {
                readAt = millis();
                ThinkKira::diagCrumb("Sensor lesen");
                envOk = environmentTelemetryModule->readForDisplay(&env);
            }
            const auto &m = env.variant.environment_metrics;
            if (!environmentTelemetryModule)
                snprintf(b, sizeof(b), "Sensor: aus");
            else if (!envOk)
                snprintf(b, sizeof(b), "Sensor: nicht gefunden");
            else {
                int n = 0;
                if (m.has_temperature)
                    n += snprintf(b + n, sizeof(b) - n, "%.1f°C ", m.temperature);
                if (m.has_relative_humidity && n < (int)sizeof(b))
                    n += snprintf(b + n, sizeof(b) - n, "%.0f%% ", m.relative_humidity);
                if (m.has_barometric_pressure && n < (int)sizeof(b))
                    snprintf(b + n, sizeof(b) - n, "%.0f hPa", m.barometric_pressure);
            }
            break;
#else
            continue;
#endif
        }
        case 'p':
            if (localPosition.latitude_i || localPosition.longitude_i)
                snprintf(b, sizeof(b), "%.4f N  %.4f O", localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7);
            else
                snprintf(b, sizeof(b), "Position: unbekannt");
            break;
        default:
            continue;
        }
        printAt(4, y, parse(b));
        y += lh;
    }
    if (lastPos) { // letzte bekannte Position, unten mittig über den Seitenpunkten
        setFont(fontSmall);
        const int16_t sl = fontSmall.lineHeight() + 2;
        int16_t yy = height() - 14 - 2 * sl;
        if (localPosition.latitude_i || localPosition.longitude_i) {
            snprintf(b, sizeof(b), "%.5f N  %.5f O", localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7);
            printAt(width() / 2, yy, parse(b), CENTER);
            const uint32_t nowUtc = getValidTime(RTCQualityDevice), at = localPosition.time;
            if (gpsFix())
                snprintf(b, sizeof(b), "Letzte Position: aktuell");
            else if (nowUtc && at && nowUtc >= at)
                snprintf(b, sizeof(b), "Letzte Position: vor %s", ago((nowUtc - at) * 1000).c_str());
            else
                snprintf(b, sizeof(b), "Letzte Position");
            printAt(width() / 2, yy + sl, parse(b), CENTER);
        } else
            printAt(width() / 2, yy + sl, parse("Letzte Position: unbekannt"), CENTER);
    }
}

void Shell::drawMessages()
{
    int unread = kiraMessages ? kiraMessages->unread() : 0;
    drawTopBar(unread ? "Nachrichten (" + std::to_string(unread) + ")" : "Nachrichten");
    int16_t y = fontSmall.lineHeight() + 8;
    const int16_t bottom = height() - 14;
    if (!kiraMessages || !kiraMessages->count()) {
        setFont(fontMedium);
        printAt(width() / 2, height() / 2, "Keine Nachrichten", CENTER, MIDDLE);
        return;
    }
    for (int i = 0; i < kiraMessages->count() && y < bottom; i++) {
        const KiraMessage &m = kiraMessages->get(i);
        setFont(fontSmall);
        std::string head = m.outgoing ? "Ich > " + nodeName(m.to) : nodeName(m.from);
        head += "  " + ago(millis() - m.atMs);
        printAt(2, y, head);
        y += fontSmall.lineHeight() + 1;
        setFont(fontMedium);
        std::string body = parse(m.text);
        uint32_t h = getWrappedTextHeight(2, width() - 4, body);
        if (y + (int32_t)h > bottom) {
            setCrop(0, y, width(), bottom - y);
            printWrapped(2, y, width() - 4, body);
            resetCrop();
            break;
        }
        printWrapped(2, y, width() - 4, body);
        y += h + 4;
    }
}

// Großer Pfeil: Spitze zeigt in Richtung angle (Grad, 0 = oben)
void Shell::drawArrow(int16_t cx, int16_t cy, int16_t r, float angle)
{
    float a = angle * (float)M_PI / 180.0f;
    auto pt = [&](float ang, float len, int16_t &x, int16_t &y) {
        x = cx + (int16_t)(sinf(ang) * len);
        y = cy - (int16_t)(cosf(ang) * len);
    };
    int16_t tx, ty, lx, ly, rx, ry, bx, by;
    pt(a, r, tx, ty);                     // Spitze
    pt(a + 2.5f, r * 0.8f, lx, ly);       // links hinten
    pt(a - 2.5f, r * 0.8f, rx, ry);       // rechts hinten
    pt(a + (float)M_PI, r * 0.35f, bx, by); // Kerbe
    fillTriangle(tx, ty, lx, ly, bx, by, BLACK);
    fillTriangle(tx, ty, rx, ry, bx, by, BLACK);
}

// Himmelsrichtung (8 Richtungen) statt Gradzahl
static const char *dirName(float deg)
{
    static const char *const D[] = {"Norden", "Nordost", "Osten", "Südost", "Süden", "Südwest", "Westen", "Nordwest"};
    int i = (int)lroundf(fmodf(fmodf(deg, 360) + 360, 360) / 45.0f) % 8;
    return D[i];
}

void Shell::drawNav()
{
    drawTopBar(kiraNav && kiraNav->tracking() ? "Navigation  [Track]" : "Navigation");
    const int16_t top = fontSmall.lineHeight() + 6;
    char b[48];
    if (!kiraNav || !kiraNav->info().havePos) {
        setFont(fontMedium);
        printAt(width() / 2, height() / 2 - 10, "Keine GPS-Position", CENTER, MIDDLE);
        setFont(fontSmall);
        printAt(width() / 2, height() / 2 + 12, parse("Unter freiem Himmel warten …"), CENTER, MIDDLE);
        return;
    }
    const NavInfo &n = kiraNav->info();
    const int16_t cx = width() / 2, cy = top + 62, r = 50;
    if (n.haveTarget) {
        setFont(fontSmall);
        std::string src; // woher die Position eines Geräte-Ziels gerade kommt
        if (n.src)
            src = std::string(" (") + (n.src == 1 ? "Live" : "Funk") +
                  (n.srcAge >= 120 ? ", " + std::to_string(n.srcAge / 60) + " min" : std::string()) + ")";
        printAt(cx, top + 2, parse(std::string(kiraNav->paused() ? "Pause: " : "Ziel: ") + kiraNav->target().name + src), CENTER);
        // in Bewegung: relativ zur Laufrichtung; im Stand: Peilung mit Norden oben
        float ang = n.moving ? n.bearing - n.course : n.bearing;
        drawArrow(cx, cy + 6, r - 6, ang);
        if (!n.moving) {
            printAt(cx, cy - r + 6, "N", CENTER);
        }
        setFont(fontLarge);
        printAt(cx, cy + r + 4, formatDistance(n.distance), CENTER);
        setFont(fontSmall);
        int16_t y = cy + r + 4 + fontLarge.lineHeight() + 2;
        if (n.moving) {
            uint32_t m = n.etaSec / 60;
            if (m >= 60)
                snprintf(b, sizeof(b), "Ziel %s  ·  %s  ·  %uh %02um", dirName(n.bearing), formatSpeed(n.speedKmh).c_str(), (unsigned)(m / 60), (unsigned)(m % 60));
            else
                snprintf(b, sizeof(b), "Ziel %s  ·  %s  ·  %u min", dirName(n.bearing), formatSpeed(n.speedKmh).c_str(), (unsigned)m);
        } else
            snprintf(b, sizeof(b), "Ziel Richtung %s · Gehe los", dirName(n.bearing));
        printAt(cx, y, parse(b), CENTER);
        return;
    }
    // Kompass ohne Ziel: Pfeil zeigt nach Norden relativ zur Laufrichtung
    setFont(fontSmall);
    printAt(cx, top + 2, n.moving ? "Kompass (aus GPS-Kurs)" : "Kompass", CENTER);
    if (n.moving) {
        drawArrow(cx, cy + 6, r - 6, -n.course);
        printAt(cx, cy + 6 - r - 2, "N", CENTER);
        setFont(fontLarge);
        printAt(cx, cy + r + 4, parse(dirName(n.course)), CENTER);
    } else {
        setFont(fontLarge);
        printAt(cx, cy, "Stand", CENTER, MIDDLE);
        setFont(fontSmall);
        printAt(cx, cy + 22, parse("Gehe los für Richtung"), CENTER, MIDDLE);
    }
    setFont(fontSmall);
    snprintf(b, sizeof(b), "%.5f  %.5f", localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7);
    printAt(cx, height() - 26, b, CENTER);
}

// Kompass-Seite: Rose dreht mit der Laufrichtung (aus dem GPS-Kurs, das Gerät hat keinen Magnetsensor).
// Oben = wohin man geht; im Stand Norden oben. Ein Ziel erscheint als Raute auf dem Ring.
void Shell::drawCompass()
{
    drawTopBar("Kompass");
    const int16_t top = fontSmall.lineHeight() + 6;
    const int16_t cx = width() / 2, r = 62, cy = top + 4 + r + 10;
    char b[48];
    const NavInfo *n = kiraNav ? &kiraNav->info() : nullptr;
    bool moving = n && n->havePos && n->moving;
    float up = moving ? n->course : 0; // Grad, die oben stehen
    auto at = [&](float deg, float rad, int16_t &x, int16_t &y) {
        float a = (deg - up) * (float)M_PI / 180;
        x = cx + (int16_t)lroundf(rad * sinf(a));
        y = cy - (int16_t)lroundf(rad * cosf(a));
    };
    drawCircle(cx, cy, r, BLACK);
    drawCircle(cx, cy, r - 1, BLACK);
    for (int d = 0; d < 360; d += 15) {
        int16_t x1, y1, x2, y2;
        at(d, r - 1, x1, y1);
        at(d, r - (d % 45 ? 5 : 10), x2, y2);
        drawLine(x1, y1, x2, y2, BLACK);
    }
    static const char *const CARD[] = {"N", "O", "S", "W"};
    for (int i = 0; i < 4; i++) {
        int16_t x, y;
        at(i * 90, r - 20, x, y);
        setFont(i == 0 ? fontLarge : fontMedium);
        if (i == 0)
            printThick(x, y, CARD[i], 1, 1);
        else
            printAt(x, y, CARD[i], CENTER, MIDDLE);
    }
    // Marke oben: Laufrichtung
    fillTriangle(cx - 7, cy - r - 9, cx + 7, cy - r - 9, cx, cy - r + 2, BLACK);
    // Ziel als Raute auf dem Ring
    if (n && n->haveTarget && n->havePos) {
        int16_t x, y;
        at(n->bearing, r, x, y);
        fillTriangle(x - 6, y, x + 6, y, x, y - 7, BLACK);
        fillTriangle(x - 6, y, x + 6, y, x, y + 7, BLACK);
    }
    // Mitte: Richtung in Grad und Himmelsrichtung
    static const char *const DIR8[] = {"N", "NO", "O", "SO", "S", "SW", "W", "NW"};
    setFont(fontLarge);
    if (moving) {
        snprintf(b, sizeof(b), "%u°", (unsigned)lroundf(n->course) % 360);
        printAt(cx, cy - 6, parse(b), CENTER, MIDDLE);
        setFont(fontMedium);
        printAt(cx, cy + 14, DIR8[((int)lroundf(n->course / 45.0f)) % 8], CENTER, MIDDLE);
    } else {
        setFont(fontMedium);
        printAt(cx, cy - 6, n && n->havePos ? "Im Stand" : "Kein GPS", CENTER, MIDDLE);
        setFont(fontSmall);
        printAt(cx, cy + 12, parse("Norden oben"), CENTER, MIDDLE);
    }
    // unten: Tempo bzw. Hinweis, Ziel
    setFont(fontSmall);
    int16_t y = cy + r + 8;
    if (moving)
        snprintf(b, sizeof(b), "%s  ·  Richtung aus GPS", formatSpeed(n->speedKmh).c_str());
    else
        snprintf(b, sizeof(b), "%s", n && n->havePos ? "Losgehen, dann dreht sich die Rose" : "Unter freiem Himmel warten …");
    printAt(cx, y, parse(b), CENTER);
    if (n && n->haveTarget && n->havePos) {
        snprintf(b, sizeof(b), "Ziel (Raute): %s, %s", dirName(n->bearing), formatDistance(n->distance).c_str());
        printAt(cx, y + fontSmall.lineHeight() + 2, parse(b), CENTER);
    }
}

// Kartenmitte: frei verschoben, sonst eigene Position, sonst Mitte der Karte
bool Shell::mapCenter(int32_t &lat, int32_t &lon)
{
    if (mapFree) {
        lat = mapLat;
        lon = mapLon;
        return true;
    }
    if (localPosition.latitude_i || localPosition.longitude_i) {
        // „Karte folgt: immer“ oder noch kein Ausschnitt: auf die eigene Position; sonst fester Ausschnitt (runOnce verschiebt)
        if (ThinkKira::settings().mapFollow == 0 || !(followLat || followLon)) {
            followLat = localPosition.latitude_i;
            followLon = localPosition.longitude_i;
        }
        lat = followLat;
        lon = followLon;
        return true;
    }
    KiraMapFile &mf = mapFile();
    if (!mf.available())
        return false;
    lat = mf.header().latMin / 2 + mf.header().latMax / 2;
    lon = mf.header().lonMin / 2 + mf.header().lonMax / 2;
    return true;
}

void Shell::mapCenterHere()
{
    followLat = localPosition.latitude_i;
    followLon = localPosition.longitude_i;
    mapCenter(mapLat, mapLon);
}

void Shell::drawMap()
{
    static const char *const DIRS[] = {"Nord", "Ost", "Süd", "West"};
    KiraMapFile &mf = mapFile();
    lastMapLat = localPosition.latitude_i; // Stand dieses Bildes (runOnce zeichnet neu, wenn man sich bewegt)
    lastMapLon = localPosition.longitude_i;
    int32_t cLat, cLon;
    bool haveCenter = mapCenter(cLat, cLon);
    const float scale = MAP_SCALES[mapZoom]; // Meter pro Pixel
    const int16_t top = fontSmall.lineHeight() + 5;
    const int16_t cx = width() / 2, cy = top + (height() - top) / 2;
    const NavInfo *nav = kiraNav ? &kiraNav->info() : nullptr;
    const float rot = (mapCourseUp && nav && nav->moving && !mapFree) ? nav->course * (float)M_PI / 180 : 0;
    const float cosLat = cosf(cLat * 1e-7f * (float)M_PI / 180);
    const float sr = sinf(rot), cr = cosf(rot);
    // Breite/Länge (1e-7) → Bildschirm
    auto toScreen = [&](double lat, double lon, int16_t &x, int16_t &y) {
        float dx = (float)((lon - cLon * 1e-7) * 111320.0 * cosLat) / scale;
        float dy = (float)((lat - cLat * 1e-7) * 110540.0) / scale;
        float rx = dx * cr - dy * sr, ry = dx * sr + dy * cr;
        x = cx + (int16_t)rx;
        y = cy - (int16_t)ry;
    };

    if (!mf.available()) {
        drawTopBar("Karte");
        setFont(fontMedium);
        printWrapped(8, height() / 2 - 30, width() - 16, parse("Keine Offline-Karte im Gerät."));
        setFont(fontSmall);
        printWrapped(8, height() / 2 + 4, width() - 16, parse("Hochladen über den Konfigurator: ThinkKira → Offline-Karte."));
        return;
    }
    if (haveCenter) {
        const MapHeader &h = mf.header();
        const float tileLat = 0.01f, tileLon = 0.015f;
        float radius = scale * 150; // Meter bis zur Bildschirmecke (mit Rand)
        float dLat = radius / 110540.0f, dLon = radius / (111320.0f * cosLat);
        float la = cLat * 1e-7f, lo = cLon * 1e-7f;
        int tx0 = (int)floorf((lo - dLon - h.lonMin * 1e-7f) / tileLon), tx1 = (int)floorf((lo + dLon - h.lonMin * 1e-7f) / tileLon);
        int ty0 = (int)floorf((la - dLat - h.latMin * 1e-7f) / tileLat), ty1 = (int)floorf((la + dLat - h.latMin * 1e-7f) / tileLat);
        std::vector<uint8_t> t;
        setFont(fontSmall);
        for (int ty = std::max(0, ty0); ty <= std::min((int)h.ny - 1, ty1); ty++)
            for (int tx = std::max(0, tx0); tx <= std::min((int)h.nx - 1, tx1); tx++) {
                if (!mf.readTile(tx, ty, t))
                    continue;
                double oLat = h.latMin * 1e-7 + ty * (double)tileLat, oLon = h.lonMin * 1e-7 + tx * (double)tileLon;
                size_t p = 0;
                while (p + 3 <= t.size()) {
                    uint8_t type = t[p];
                    uint16_t n = t[p + 1] | (t[p + 2] << 8);
                    p += 3;
                    if (p + 4u * n > t.size())
                        break;
                    // je Zoomstufe nur passende Objekte zeigen (Wohnstraßen ab 0.8.2 in jeder Stufe)
                    bool show = !((mapZoom >= MAP_ZOOM_DEFAULT + 1 && (type == MT_PATH || type == MT_POI)) ||
                                  (mapZoom >= MAP_ZOOM_DEFAULT + 2 && (type == MT_TRACK || type == MT_SUBURB || type == MT_VILLAGE)));
                    int32_t qa = 0, qo = 0;
                    int16_t px = 0, py = 0;
                    for (uint16_t i = 0; i < n; i++, p += 4) {
                        qa += (int16_t)(t[p] | (t[p + 1] << 8));
                        qo += (int16_t)(t[p + 2] | (t[p + 3] << 8));
                        int16_t x, y;
                        toScreen(oLat + qa * 1e-5, oLon + qo * 1e-5, x, y);
                        if (i && show) {
                            if (type == MT_RAIL || type == MT_TRACK || type == MT_PATH) {
                                // gestrichelt: nur jeden zweiten Abschnitt halb zeichnen
                                drawLine(px, py, (px + x) / 2, (py + y) / 2, BLACK);
                            } else {
                                drawLine(px, py, x, y, BLACK);
                                if (type == MT_MAJOR || type == MT_WATERWAY)
                                    drawLine(px + 1, py, x + 1, y, BLACK);
                            }
                        }
                        px = x;
                        py = y;
                    }
                    if (type >= MT_CITY) { // Name
                        if (p >= t.size())
                            break;
                        uint8_t len = t[p++];
                        if (p + len > t.size())
                            break;
                        if (show && px > 0 && px < width() && py > top && py < height())
                            printAt(px, py, parse(std::string((const char *)&t[p], len)), CENTER, MIDDLE);
                        p += len;
                    }
                }
            }

        // Wegpunkte und Linie zum Ziel
        if (kiraNav) {
            for (const Waypoint &w : kiraNav->waypoints()) {
                int16_t x, y;
                toScreen(w.lat * 1e-7, w.lon * 1e-7, x, y);
                if (x > 2 && x < width() - 2 && y > top && y < height() - 2) {
                    fillRect(x - 2, y - 2, 5, 5, BLACK);
                    if (mapZoom <= MAP_ZOOM_DEFAULT)
                        printAt(x + 4, y, parse(w.name), LEFT, MIDDLE);
                }
            }
            if (nav && nav->haveTarget && nav->havePos) {
                int16_t x1, y1, x2, y2;
                toScreen(localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7, x1, y1);
                toScreen(kiraNav->target().lat * 1e-7, kiraNav->target().lon * 1e-7, x2, y2);
                for (int k = 0; k < 20; k += 2) // gestrichelt
                    drawLine(x1 + (x2 - x1) * k / 20, y1 + (y2 - y1) * k / 20, x1 + (x2 - x1) * (k + 1) / 20,
                             y1 + (y2 - y1) * (k + 1) / 20, BLACK);
                drawCircle(x2, y2, 5, BLACK);
            }
        }
        // eigene Position
        if (localPosition.latitude_i || localPosition.longitude_i) {
            int16_t x, y;
            toScreen(localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7, x, y);
            fillCircle(x, y, 5, WHITE);
            drawCircle(x, y, 5, BLACK);
            fillCircle(x, y, 2, BLACK);
            if (nav && nav->moving) { // Laufrichtung: Spitze vor dem Punkt
                float a = nav->course * (float)M_PI / 180 - rot;
                float dx = sinf(a), dy = -cosf(a);
                int16_t tx = x + (int16_t)(dx * 16), ty = y + (int16_t)(dy * 16);
                int16_t bx = x + (int16_t)(dx * 7), by = y + (int16_t)(dy * 7);
                int16_t px = (int16_t)(-dy * 5), py = (int16_t)(dx * 5);
                fillTriangle(tx, ty, bx + px, by + py, bx - px, by - py, BLACK);
            }
        }
        if (mapFree) { // Fadenkreuz in der Mitte
            drawLine(cx - 6, cy, cx + 6, cy, BLACK);
            drawLine(cx, cy - 6, cx, cy + 6, BLACK);
        }
    }

    // Kopfzeile + Maßstab + Hinweise über der Karte
    fillRect(0, 0, width(), top, WHITE);
    char b[40];
    snprintf(b, sizeof(b), "Karte  %s%s", formatDistance(scale * 50).c_str(), rot != 0 ? "  (Laufr.)" : "");
    drawTopBar(b);
    drawLine(4, height() - 4, 54, height() - 4, BLACK); // Maßstab: 50 Pixel
    drawLine(4, height() - 7, 4, height() - 1, BLACK);
    drawLine(54, height() - 7, 54, height() - 1, BLACK);
    setFont(fontSmall);
    if (mapPan) {
        std::string hint = std::string("Schieben: ") + DIRS[mapDir] + "  ·  Zurück = Richtung";
        fillRect(0, top + 1, width(), fontSmall.lineHeight() + 3, WHITE);
        printAt(cx, top + 2, parse(hint), CENTER);
    }
}

void Shell::drawNodes()
{
    drawTopBar("Knoten (" + std::to_string(nodeDB->getNumOnlineMeshNodes()) + " online)");
    std::vector<meshtastic_NodeInfoLite *> list;
    for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
        meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
        if (n && n->num != nodeDB->getNodeNum())
            list.push_back(n);
    }
    std::sort(list.begin(), list.end(), [](auto *a, auto *b) { return a->last_heard > b->last_heard; });
    setFont(fontSmall);
    int16_t y = fontSmall.lineHeight() + 8;
    const int16_t lh = fontSmall.lineHeight() + 4, bottom = height() - 14;
    uint32_t now = getValidTime(RTCQualityDevice);
    if (list.empty()) {
        setFont(fontMedium);
        printAt(width() / 2, height() / 2, "Noch keine Knoten", CENTER, MIDDLE);
        return;
    }
    for (auto *n : list) {
        if (y + lh > bottom)
            break;
        printAt(2, y, nodeName(n->num));
        char b[32];
        std::string right;
        if (n->has_hops_away && n->hops_away) {
            snprintf(b, sizeof(b), "%u Spr. ", (unsigned)n->hops_away);
            right += b;
        } else {
            snprintf(b, sizeof(b), "%.0fdB ", n->snr);
            right += b;
        }
        if (n->last_heard && now > n->last_heard)
            right += ago((now - n->last_heard) * 1000);
        printAt(width() - 2, y, parse(right), RIGHT);
        y += lh;
    }
}

void Shell::drawSettings()
{
    drawTopBar("Einstellungen");
    int16_t y = fontSmall.lineHeight() + 10;
    const int16_t lh = fontMedium.lineHeight() + 4;
    static const char *const LIGHT[] = {"aus", "bei Taste", "immer"};
    // Bausteine aus dem Designer (ab 0.8.25), Standard: Funk, Licht, Töne, Bluetooth, WLAN, Hinweis
    for (const char *w = ThinkKira::settingsWidgets(); *w && y < height() - 16; w++) {
        setFont(fontMedium);
        std::string t;
        switch (*w) {
        case 'f':
            t = std::string("Funk: ") + radioModeName(ThinkKira::settings().radioMode);
            break;
        case 'l':
            t = std::string("Licht: ") + LIGHT[ThinkKira::settings().light % 3];
            break;
        case 't':
            t = config.device.buzzer_mode == meshtastic_Config_DeviceConfig_BuzzerMode_DISABLED ? "Töne: aus" : "Töne: an";
            break;
        case 'b':
            t = config.bluetooth.enabled && !config.network.wifi_enabled ? "Bluetooth: an" : "Bluetooth: aus";
            break;
        case 'w': {
            std::string ws = ThinkKira::wifiCurrent();
            t = ws.size() ? "WLAN: " + ws : std::string(config.network.wifi_enabled ? "WLAN: nicht verbunden" : "WLAN: aus");
            break;
        }
        case 'p':
            t = std::string("Energie: ") + ThinkKira::profileName(ThinkKira::currentProfile());
            break;
        case 'a':
            if (!powerStatus || !powerStatus->getHasBattery())
                continue;
            t = "Akku " + std::to_string(ThinkKira::batteryShown()) + " %";
            if (powerStatus->getHasUSB())
                t += " (USB)";
            else if (ThinkKira::batteryRate10() > 0)
                t += ", ~" + std::to_string(ThinkKira::batteryShown() * 10 / ThinkKira::batteryRate10()) + " h";
            break;
        case 'g':
            t = gpsStateText();
            break;
        case 'v':
            t = "ThinkKira " THINKKIRA_VERSION;
            break;
        case 'n':
            t = owner.long_name;
            break;
        case 'u':
            t = ThinkKira::updateInfo().state == ThinkKira::UpdState::AVAILABLE ? "Update " + ThinkKira::updateInfo().latest + " verfügbar"
                                                                               : std::string("Kein Update");
            break;
        case 'h':
            y += 2;
            setFont(fontSmall);
            printWrapped(4, y, width() - 8, parse("Lang drücken öffnet das Menü."));
            y += 2 * (fontSmall.lineHeight() + 2);
            continue;
        default:
            continue;
        }
        printAt(4, y, parse(t));
        y += lh;
    }
}

void Shell::drawMenu(const Menu &m)
{
    mqMax = 0;
    drawTopBar(m.title);
    setFont(fontMedium);
    const int16_t rowH = fontMedium.lineHeight() + 6;
    const int16_t top = fontSmall.lineHeight() + 6;
    const int visible = (height() - top - 2) / rowH;
    int first = 0;
    if (m.sel >= visible)
        first = m.sel - visible + 1;
    for (int i = first; i < (int)m.items.size() && i < first + visible; i++) {
        int16_t y = top + (i - first) * rowH;
        if (i == m.sel) {
            fillRect(0, y, width(), rowH, BLACK);
            setTextColor(WHITE);
        }
        // zu lang: nur die markierte Zeile läuft (Versatz kommt aus runOnce)
        const std::string text = parse(m.items[i].label);
        const int16_t over = i == m.sel ? (int16_t)getTextWidth(text) - (width() - 12) : 0;
        if (over > 0)
            mqMax = std::max(mqMax, over);
        printAt(6 - (over > 0 ? std::min(mqOffset, over) : 0), y + rowH / 2, text, LEFT, MIDDLE);
        setTextColor(BLACK);
    }
    drawScrollHints(first > 0, first + visible < (int)m.items.size());
}

void Shell::drawInfo()
{
    drawTopBar(infoTitle);
    setFont(fontMedium);
    int16_t y = fontSmall.lineHeight() + 10;
    for (const std::string &l : infoLines) {
        if (y > height() - 20)
            break;
        uint32_t h = getWrappedTextHeight(4, width() - 8, parse(l));
        printWrapped(4, y, width() - 8, parse(l));
        y += h + 2;
    }
    setFont(fontSmall);
    printAt(width() / 2, height() - 12, parse("Taste = zurück"), CENTER);
}

void Shell::drawSos()
{
    fillRect(0, 0, width(), height(), BLACK);
    setTextColor(WHITE);
    setFont(fontLarge);
    printThick(width() / 2, height() / 3, "SOS", 3, 3);
    setFont(fontMedium);
    if (sos == SOS_COUNTDOWN) {
        uint32_t left = sosCountdownMs() - std::min(sosCountdownMs(), millis() - sosStart);
        char b[40];
        snprintf(b, sizeof(b), "Sende in %u s", (unsigned)((left + 999) / 1000));
        printAt(width() / 2, height() / 2 + 10, b, CENTER, MIDDLE);
        printAt(width() / 2, height() - 30, "Taste = Abbruch", CENTER, MIDDLE);
    } else {
        char b[40];
        snprintf(b, sizeof(b), "Gesendet: %lu x", (unsigned long)sosCount);
        printAt(width() / 2, height() / 2 + 10, b, CENTER, MIDDLE);
        const ThinkKira::Settings &st = ThinkKira::settings();
        snprintf(b, sizeof(b), "Wiederholung: %u s%s", (unsigned)st.sosRepeat, st.sosMode == 2 ? ", eigene" : "");
        printAt(width() / 2, height() / 2 + 32, b, CENTER, MIDDLE);
        if (st.liveUrl[0]) // Live-Stand, z. B. „WLAN ist aus“
            printAt(width() / 2, height() / 2 + 54, ("Live: " + ThinkKira::liveStatus()).c_str(), CENTER, MIDDLE);
        printAt(width() / 2, height() - 30, "Taste = Beenden", CENTER, MIDDLE);
    }
    setTextColor(BLACK);
}

// Menü „Update“: Stand anzeigen, bei neuer Version „Jetzt installieren“ (erst nach Tastendruck)
void Shell::showUpdateMenu()
{
    using namespace ThinkKira;
    const UpdateInfo &u = updateInfo();
    Menu m{"Update", {}};
    m.items.push_back({"Installiert: " THINKKIRA_VERSION, nullptr});
    switch (u.state) {
    case UpdState::CHECKING:
        m.items.push_back({"Suche …", nullptr});
        break;
    case UpdState::NONE:
    case UpdState::AVAILABLE: {
        bool fresh = u.state == UpdState::AVAILABLE;
        m.items.push_back({fresh ? "Neu: " + u.latest : "Aktuell (neueste: " + u.latest + ")", nullptr});
        // „Erneut installieren“ lädt dieselbe Version nochmal (z. B. um das Update am Gerät zu testen)
        m.items.push_back({fresh ? "Jetzt installieren" : "Erneut installieren", [this]() {
                               std::string err;
                               closeMenus();
                               if (!updateInstall(err))
                                   return showInfo("Update", {"Nicht möglich:", err});
                               showInfo("Update läuft", {"Lädt " + updateInfo().latest + " über WLAN.", "Dauert 2–4 Minuten.",
                                                         "Blaue LED blinkt dabei.", "Nicht ausschalten!", "Danach startet ThinkKira neu."});
                               rebootAtMsec = millis() + 3000;
                           }});
        break;
    }
    case UpdState::ERROR:
        m.items.push_back({"Fehler: " + u.error, nullptr});
        break;
    default:
        m.items.push_back({"Kein WLAN: in den Einstellungen einschalten", nullptr});
        break;
    }
    m.items.push_back({"Nochmal suchen", [this]() { ThinkKira::updateCheckNow(); showUpdateMenu(); }});
    if (!stack.empty() && stack.back().title == "Update")
        stack.pop_back(); // ersetzen statt stapeln
    pushMenu(m);
}

// Wecker: Liste (Auswahl öffnet Bearbeiten). Bearbeiten ersetzt die Liste, damit es bei 2 Ebenen bleibt.
void Shell::showAlarmMenu(int sel)
{
    using namespace ThinkKira;
    Menu m{"Wecker", {}};
    auto &l = alarms();
    char b[48];
    for (size_t i = 0; i < l.size(); i++) {
        snprintf(b, sizeof(b), "%s %s %s", formatClock(l[i].hour, l[i].minute).c_str(), alarmDays(l[i].days).c_str(), l[i].on ? "an" : "aus");
        m.items.push_back({b, [this, i]() { showAlarmEdit(i, 0); }});
    }
    if (l.size() < (size_t)ALARM_MAX)
        m.items.push_back({"Neuer Wecker", [this]() {
                               alarms().push_back(Alarm());
                               saveAlarms();
                               showAlarmEdit(alarms().size() - 1, 0);
                           }});
    if (l.empty())
        m.items.push_back({"Noch kein Wecker", nullptr});
    m.sel = sel < (int)m.items.size() ? sel : 0;
    replaceMenu(m, {"Wecker", "Wecker bearbeiten"});
}

void Shell::showAlarmEdit(size_t i, int sel)
{
    using namespace ThinkKira;
    auto &l = alarms();
    if (i >= l.size())
        return showAlarmMenu(0);
    Alarm &a = l[i];
    Menu m{"Wecker bearbeiten", {}};
    char b[48];
    snprintf(b, sizeof(b), "%s  %s", formatClock(a.hour, a.minute).c_str(), a.label.c_str());
    m.items.push_back({b, nullptr});
    auto change = [this, i](int at, std::function<void(Alarm &)> f) {
        return [this, i, at, f]() {
            f(alarms()[i]);
            saveAlarms();
            showAlarmEdit(i, at);
        };
    };
    m.items.push_back({std::string("Wecker: ") + (a.on ? "an" : "aus"), change(1, [](Alarm &x) { x.on = !x.on; })});
    m.items.push_back({"Stunde +1", change(2, [](Alarm &x) { x.hour = (x.hour + 1) % 24; })});
    m.items.push_back({"Stunde -1", change(3, [](Alarm &x) { x.hour = (x.hour + 23) % 24; })});
    m.items.push_back({"Minute +5", change(4, [](Alarm &x) { x.minute = (x.minute / 5 * 5 + 5) % 60; })});
    m.items.push_back({"Minute -5", change(5, [](Alarm &x) { x.minute = (x.minute / 5 * 5 + 55) % 60; })});
    m.items.push_back({"Tage: " + alarmDays(a.days), change(6, [](Alarm &x) {
                           static const uint8_t P[] = {0x1F, 0x7F, 0x60, 0};
                           int k = 0;
                           while (k < 4 && P[k] != x.days)
                               k++;
                           x.days = P[(k + 1) % 4];
                       })});
    m.items.push_back({"Löschen", [this, i]() {
                           alarms().erase(alarms().begin() + i);
                           saveAlarms();
                           showAlarmMenu(0);
                       }});
    m.items.push_back({"Fertig", [this, i]() { showAlarmMenu((int)i); }});
    m.sel = sel < (int)m.items.size() ? sel : 0;
    replaceMenu(m, {"Wecker", "Wecker bearbeiten"});
}

// Menü zeigen und dabei ein eigenes, schon offenes Menü (Titel in titles) ersetzen statt zu stapeln
void Shell::replaceMenu(const Menu &m, std::initializer_list<const char *> titles)
{
    if (!stack.empty())
        for (const char *t : titles)
            if (stack.back().title == t) {
                stack.pop_back();
                break;
            }
    if (stack.size() >= 2)
        stack.back() = m;
    else
        stack.push_back(m);
    redraw();
}

// Energiesparprofile: Auswahl, danach (falls nötig) Neustart
void Shell::showProfileMenu()
{
    pushMenu(buildProfileMenu());
}

// Bis 0.8.23 wurden Akku, Spannung und Verbrauch nur beim Öffnen eingetragen: bei offenem Menü standen dort
// stundenlang die alten Werte (Sven: 80 %, 3,83 V nach 30 min unverändert). runOnce baut es alle 30 s neu.
Shell::Menu Shell::buildProfileMenu()
{
    using namespace ThinkKira;
    uint8_t cur = currentProfile();
    Menu m{"Energie", {}};
    char b[40];
    if (powerStatus && powerStatus->getHasBattery()) {
        snprintf(b, sizeof(b), "Akku %d %%%s", ThinkKira::batteryShown(), powerStatus->getIsCharging() ? ", lädt" : "");
        m.items.push_back({b, nullptr});
        const int mv = powerStatus->getBatteryVoltageMv(); // Prozent kommen nur aus der Spannung: zur Kontrolle anzeigen
        snprintf(b, sizeof(b), "Spannung %d,%02d V", mv / 1000, (mv % 1000) / 10);
        m.items.push_back({b, nullptr});
        // Verbrauch (Messung ab 15 min nach Abstecken, Wert nach 1 h) und grob geschätzte Restzeit
        const int r = batteryRate10();
        if (r > 0) {
            snprintf(b, sizeof(b), "Verbrauch %d,%d %%/h", r / 10, r % 10);
            m.items.push_back({b, nullptr});
            snprintf(b, sizeof(b), "Reicht noch ~%d h", ThinkKira::batteryShown() * 10 / r);
            m.items.push_back({b, nullptr});
        } else if (!powerStatus->getHasUSB())
            m.items.push_back({r == 0 ? "Verbrauch: noch kein Abfall" : "Verbrauch: misst (1,25 h)", nullptr});
    }
    for (uint8_t p : PROFILE_ORDER) {
        if (p == cur)
            m.sel = m.items.size();
        m.items.push_back({std::string(p == cur ? "> " : "  ") + profileName(p), [this, p]() {
                               bool reboot = applyProfile(p);
                               closeMenus();
                               std::vector<std::string> l = {profileShort(p)};
                               if (reboot) {
                                   l.push_back("Neustart …");
                                   rebootAtMsec = millis() + 2500;
                               }
                               showInfo(profileName(p), l);
                           }});
    }
    if (cur == PROF_CUSTOM)
        m.items.push_back({"Jetzt: eigene Einstellungen", nullptr});
    if (cur == PROF_AUTO) {
        m.items.push_back({autoState(), nullptr});
        // GPS in Ruhe einstellbar (ab 0.8.13): 2 / 5 / 15 min oder immer an
        m.items.push_back({std::string("GPS in Ruhe: ") + gpsRestName(ThinkKira::settings().gpsRest), [this]() {
                               ThinkKira::Settings &s = ThinkKira::settings();
                               s.gpsRest = (s.gpsRest + 1) % 4;
                               saveSettings();
                               closeMenus();
                               showProfileMenu();
                           }});
    }
    return m;
}

// Uhrzeit & Zeitzone: eine Ebene, wird nach jeder Änderung neu aufgebaut (Auswahl bleibt stehen)
void Shell::showTimeMenu(int sel)
{
    using namespace ThinkKira;
    TimeZone z = timeZone();
    Menu m{"Uhrzeit", {}};
    uint32_t t = getValidTime(RTCQualityDevice, true);
    char b[48];
    if (t) {
        time_t tt = t;
        struct tm lt;
        gmtime_r(&tt, &lt); // t ist schon Ortszeit
        static const char *const WD[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
        static const char *const WE[] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
        snprintf(b, sizeof(b), "%s  %s %02d.%02d.%04d", formatClock(lt.tm_hour, lt.tm_min).c_str(), (english() ? WE : WD)[lt.tm_wday], lt.tm_mday, lt.tm_mon + 1,
                 lt.tm_year + 1900);
        m.items.push_back({b, nullptr});
    } else
        m.items.push_back({"Uhr noch nicht gestellt", nullptr});
    auto adj = [this](int32_t d, int at) {
        return [this, d, at]() {
            if (!ThinkKira::adjustClock(d))
                toast("Uhr lässt sich nicht stellen");
            showTimeMenu(at);
        };
    };
    m.items.push_back({"Stunde +1", adj(3600, 1)});
    m.items.push_back({"Stunde -1", adj(-3600, 2)});
    m.items.push_back({"Minute +10", adj(600, 3)});
    m.items.push_back({"Minute -10", adj(-600, 4)});
    m.items.push_back({"Minute +1", adj(60, 5)});
    m.items.push_back({"Minute -1", adj(-60, 6)});
    m.items.push_back({std::string("Zeitzone: ") + (z.custom ? std::string("eigene") : tzLabel(z.offsetMin)), [this]() {
                           TimeZone c = timeZone();
                           Menu l{"Zeitzone", {}};
                           for (int16_t off = -12 * 60; off <= 14 * 60; off += 60) {
                               if (!c.custom && off == c.offsetMin)
                                   l.sel = l.items.size();
                               l.items.push_back({tzLabel(off) + (off == 60 ? " (Deutschland)" : ""), [this, off]() {
                                                      TimeZone n = timeZone();
                                                      setTimeZone(off, n.custom ? DST_AUTO : n.dst);
                                                      showTimeMenu(7);
                                                  }});
                           }
                           stack.pop_back();
                           pushMenu(l);
                       }});
    m.items.push_back({std::string("Sommerzeit: ") + dstLabel(z.dst), [this]() {
                           TimeZone c = timeZone();
                           setTimeZone(c.custom ? 60 : c.offsetMin, (DstMode)((c.dst + 1) % 3));
                           showTimeMenu(8);
                       }});
    m.items.push_back({"Wird von GPS und App automatisch gestellt", nullptr});
    m.sel = sel < (int)m.items.size() ? sel : 0;
    if (!stack.empty() && (stack.back().title == "Uhrzeit" || stack.back().title == "Zeitzone"))
        stack.pop_back(); // ersetzen statt stapeln
    if (stack.size() >= 2)
        stack.back() = m;
    else
        stack.push_back(m);
    redraw();
}

// Alle Zeichnungen laufen hier durch; beim dunklen Schoner werden Schwarz und Weiß getauscht
void Shell::drawPixel(int16_t x, int16_t y, uint16_t color)
{
    Applet::drawPixel(x, y, invertDraw ? (color == BLACK ? WHITE : BLACK) : color);
}

// Bildschirmschoner (Stil aus den Einstellungen): Uhr, Logo, eigenes Bild (mit/ohne Uhr), Infos, eigener Text. Jede Taste weckt.
void Shell::drawSaver()
{
    using namespace ThinkKira;
    const ThinkKira::Settings &st = ThinkKira::settings();
    uint32_t t = getValidTime(RTCQualityDevice, true);
    char b[48];
    const int16_t cx = width() / 2, cy = height() / 2;
    struct tm lt = {};
    if (t) {
        time_t tt = t;
        gmtime_r(&tt, &lt);
    }
    static const char *const WD[] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
    auto bigClock = [&](int16_t y, uint8_t thick) {
        setFont(fontLarge);
        snprintf(b, sizeof(b), "%s", t ? formatClock(lt.tm_hour, lt.tm_min, false).c_str() : "--:--");
        printThick(cx, y, b, thick, thick);
    };
    auto date = [&](int16_t y) {
        if (!t)
            return;
        setFont(fontMedium);
        snprintf(b, sizeof(b), "%s, %d.%d.", WD[lt.tm_wday], lt.tm_mday, lt.tm_mon + 1);
        printAt(cx, y, parse(b), CENTER, MIDDLE);
    };
    int unread = kiraMessages ? kiraMessages->unread() : 0;
    uint8_t style = st.saverStyle;
    if ((style == SAVER_IMAGE || style == SAVER_IMAGE_CLOCK) && (saverImgRev != saverRev || saverImg.empty())) {
        saverImgRev = saverRev;
        saverImage(saverImg);
    }
    if ((style == SAVER_IMAGE || style == SAVER_IMAGE_CLOCK) && saverImg.empty())
        style = SAVER_LOGO; // noch kein Bild hochgeladen

    switch (style) {
    case SAVER_LOGO: {
        // devsven-Logo wie beim Start; darunter wahlweise Uhr, Uhr + Datum oder Name + Akku
        const uint8_t extra = st.saverLogo & 3;
        const int16_t ly = extra ? 8 : (height() - KIRA_LOGO_H) / 2;
        drawXBitmap(cx - KIRA_LOGO_W / 2, ly, KIRA_LOGO, KIRA_LOGO_W, KIRA_LOGO_H, BLACK);
        int16_t y = ly + KIRA_LOGO_H + 6;
        if (extra == 1 || extra == 2) {
            setFont(fontLarge);
            snprintf(b, sizeof(b), "%s", t ? formatClock(lt.tm_hour, lt.tm_min, false).c_str() : "--:--");
            printThick(cx, y + fontLarge.lineHeight() / 2, b, 2, 1);
            y += fontLarge.lineHeight() + 6;
            if (extra == 2 && t) {
                setFont(fontMedium);
                snprintf(b, sizeof(b), "%s, %d.%d.", WD[lt.tm_wday], lt.tm_mday, lt.tm_mon + 1);
                printAt(cx, y + fontMedium.lineHeight() / 2, parse(b), CENTER, MIDDLE);
            }
        } else if (extra == 3) {
            setFont(fontMedium);
            printAt(cx, y + fontMedium.lineHeight() / 2, parse(nodeName(nodeDB->getNodeNum())), CENTER, MIDDLE);
            y += fontMedium.lineHeight() + 6;
            setFont(fontSmall);
            std::string sub;
            if (powerStatus && powerStatus->getHasBattery())
                sub = "Akku " + std::to_string(ThinkKira::batteryShown()) + " %";
            if (unread)
                sub += (sub.empty() ? "" : "  ·  ") + std::to_string(unread) + " neu";
            printAt(cx, y + fontSmall.lineHeight() / 2, parse(sub), CENTER, MIDDLE);
        }
        break;
    }
    case SAVER_IMAGE:
    case SAVER_IMAGE_CLOCK: {
        const int16_t ox = (width() - SAVER_W) / 2, oy = (height() - SAVER_H) / 2;
        for (int y = 0; y < SAVER_H; y++)
            for (int x = 0; x < SAVER_W; x++)
                if (saverImg[y * (SAVER_W / 8) + x / 8] & (0x80 >> (x & 7)))
                    drawPixel(ox + x, oy + y, BLACK);
        if (style == SAVER_IMAGE_CLOCK) {
            setFont(fontLarge);
            snprintf(b, sizeof(b), "%s", t ? formatClock(lt.tm_hour, lt.tm_min, false).c_str() : "--:--");
            int16_t w = getTextWidth(b) + 16, h = fontLarge.lineHeight() + 10;
            fillRect(cx - w / 2, height() - h - 4, w, h, WHITE);
            drawRect(cx - w / 2, height() - h - 4, w, h, BLACK);
            printThick(cx, height() - 4 - h / 2, b, 1, 1);
        }
        break;
    }
    case SAVER_INFO: {
        bigClock(36, 2);
        date(70);
        setFont(fontSmall);
        int16_t y = 92;
        auto line = [&](const std::string &x) {
            printAt(8, y, parse(x));
            y += fontSmall.lineHeight() + 4;
        };
        if (powerStatus && powerStatus->getHasBattery())
            line("Akku: " + std::to_string(ThinkKira::batteryShown()) + " %" + (powerStatus->getIsCharging() ? " (lädt)" : ""));
        line(unread ? "Neue Nachrichten: " + std::to_string(unread) : "Keine neuen Nachrichten");
        line("Knoten online: " + std::to_string(nodeDB->getNumOnlineMeshNodes()));
        if (gpsStatus)
            line(gpsStateText());
        // nächster Wecker
        int best = -1;
        for (const Alarm &a : alarms())
            if (a.on && (best < 0 || (a.hour * 60 + a.minute - lt.tm_hour * 60 - lt.tm_min + 1440) % 1440 < best))
                best = (a.hour * 60 + a.minute - lt.tm_hour * 60 - lt.tm_min + 1440) % 1440;
        if (best >= 0) {
            snprintf(b, sizeof(b), "Wecker: %s", formatClock(((lt.tm_hour * 60 + lt.tm_min + best) / 60) % 24, (lt.tm_min + best) % 60).c_str());
            line(b);
        }
        if (kiraNav && kiraNav->info().haveTarget)
            line(std::string("Ziel ") + kiraNav->target().name + ": " + formatDistance(kiraNav->info().distance));
        break;
    }
    case SAVER_TEXT: {
        std::string txt = st.saverText[0] ? st.saverText : "ThinkKira";
        for (char &c : txt)
            if (c == ';')
                c = '\n';
        bigClock(30, 1);
        setFont(fontMedium);
        printWrapped(8, 62, width() - 16, parse(txt));
        break;
    }
    default: // Uhr
        bigClock(cy - 28, 3);
        date(cy + 8);
        if (unread) {
            setFont(fontMedium);
            snprintf(b, sizeof(b), "%d neue Nachricht%s", unread, unread == 1 ? "" : "en");
            printAt(cx, cy + 36, parse(b), CENTER, MIDDLE);
        }
        break;
    }
}

void Shell::drawOff()
{
    setFont(fontMedium);
    printAt(width() / 2, height() / 2 - 10, "ThinkKira", CENTER, MIDDLE);
    setFont(fontSmall);
    printAt(width() / 2, height() / 2 + 12, "Taste = Bildschirm an", CENTER, MIDDLE);
}

} // namespace ThinkKira

#endif
