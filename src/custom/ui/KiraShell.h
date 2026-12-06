// ThinkKira – eigene Oberfläche: 6 Seiten im Kreis, Menüs mit max. 2 Ebenen, SOS, Ausschalten.
// Tasten:
//   Haupttaste: kurz = nächste Seite / nächster Eintrag, lang (0,5 s) = Menü öffnen / auswählen, 4 s = Ausschalten
//   Zweittaste: kurz = vorherige Seite / eine Ebene zurück, lang (0,5 s) = Startseite, 3 s = SOS (5 s Countdown)
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#if defined(THINKKIRA) && defined(MESHTASTIC_INCLUDE_INKHUD)

#include "concurrency/OSThread.h"
#include "custom/core/KiraMenu.h"
#include "custom/core/KiraSettings.h"
#include "graphics/niche/InkHUD/Applet.h"
#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

namespace ThinkKira
{

class Shell : public NicheGraphics::InkHUD::Applet, private concurrency::OSThread
{
  public:
    Shell(uint8_t mainPin, uint8_t auxPin, std::function<void(bool)> backlight);
    static Shell *instance;

    void onRender(bool full) override;
    void onActivate() override;
    void onForeground() override;
    void onButtonShortPress() override; // Haupttaste kurz (über InkHUD)
    void onButtonLongPress() override;  // Haupttaste lang (über InkHUD)
    void auxShort();                    // Zweittaste kurz (direkt aus nicheGraphics.h)
    void auxLong();                     // Zweittaste lang
    void keyDown();                     // jede Taste gedrückt (Licht, Halten messen)

    enum Page : uint8_t { P_START, P_MSG, P_NAV, P_MAP, P_NODES, P_SET, P_COMPASS, P_COUNT };
  private:
    struct Item {
        std::string label;
        std::function<void()> action;
    };
    struct Menu {
        std::string title;
        std::vector<Item> items;
        int sel = 0;
    };
    enum SosState : uint8_t { SOS_OFF, SOS_COUNTDOWN, SOS_ACTIVE };

    int32_t runOnce() override;

    // Navigation
    void changePage(int dir);
    void goHome();
    void openPageMenu();
    void pushMenu(const Menu &m);
    Menu buildProfileMenu();
    void closeMenus();
    void showInfo(const std::string &title, const std::vector<std::string> &lines);
    void toast(const std::string &text);
    bool consumeSpecial(); // SOS abbrechen, Info schließen, Bildschirm wecken
    void redraw(bool full = false);
    void redrawPassive();

    // Menüs der Seiten
    Menu buildMenu(const std::string &title, const std::vector<MenuEntry> &entries);
    bool runAction(const std::string &id);
    std::string actionLabel(const std::string &id);
    void gesture(char role); // Rolle aus der Tastenbelegung ausführen
    Menu menuQuickReplies(uint32_t to, uint8_t channel, const std::string &title);
    Menu menuNodeList();
    void showUpdateMenu();
    void showTimeMenu(int sel);
    void showProfileMenu();
    void showAlarmMenu(int sel);
    void showAlarmEdit(size_t i, int sel);
    void replaceMenu(const Menu &m, std::initializer_list<const char *> titles);
    Menu menuWaypoints(bool manage);
    Menu menuTracks();
    void startRouteNo(size_t no);
    Menu menuTargets();
    void targetWaypoint(size_t i);
    Menu menuNode(uint32_t num);

    // Zeichnen
    void drawTopBar(const std::string &title);
    int16_t drawBarItem(char c, int16_t x, bool fromRight, const std::string &title, int16_t h); // Breite des Bausteins
    uint32_t barSig();                                                                          // ändert sich, wenn die Statuszeile neu muss
    void drawPageDots();
    void drawStart();
    void drawMessages();
    void drawNav();
    void drawCompass();
    void drawArrow(int16_t cx, int16_t cy, int16_t r, float angle);
    void drawMap();
    bool mapCenter(int32_t &lat, int32_t &lon);
    void mapCenterHere();
    void drawNodes();
    void drawSettings();
    void drawMenu(const Menu &m);
    void drawInfo();
    void drawSos();
    void drawOff();
    void drawSaver();
    void drawPixel(int16_t x, int16_t y, uint16_t color) override;
    void applyRefresh();

    // Aktionen
    void setLight(bool on);
    void lightActivity();
    ThinkKira::LightMode lightMode() const;
    uint32_t lightTimeoutMs(ThinkKira::LightMode lm) const; // 0 = bis Schoner, UINT32_MAX = nie
    void startSos();
    void stopSos();
    void sendSos();
    void activateSos(); // nach dem Countdown: SOS starten (eigene Einstellungen: Live an)
    std::string nodeName(uint32_t num);
    std::string ago(uint32_t ms);

    uint8_t mainPin, auxPin;
    std::function<void(bool)> backlight;
    bool lightOn = false;
    uint32_t lightUntil = 0;

    Page page = P_START;
    Page homePage();
    std::vector<Menu> stack; // leer = Seitenansicht; max. 2 Ebenen
    bool infoOpen = false;
    std::string infoTitle;
    std::vector<std::string> infoLines;
    std::string toastText;
    uint32_t toastUntil = 0;
    // Laufschrift für die markierte Menüzeile, wenn zu lang (ab 0.8.17): nach 3 s gleichmäßig durchlaufen, 3 Durchgänge
    uint32_t mqStart = 0, mqKey = 0;
    int16_t mqOffset = 0, mqMax = 0;
    uint8_t mqRounds = 0;
    bool screenOff = false;
    bool saverOn = false, forceFull = false;
    bool invertDraw = false; // Schoner dunkel: Farben beim Zeichnen tauschen
    uint32_t lastKeyAt = 0, saverMinute = 0;
    std::vector<uint8_t> saverImg; // Bild des Bildschirmschoners (5000 Byte, nur geladen wenn gebraucht)
    uint8_t saverImgRev = 0xFF, lastRefresh = 0xFF;

    SosState sos = SOS_OFF;
    uint32_t sosStart = 0, sosLastSend = 0, sosHookSend = 0;
    uint32_t sosCount = 0;
    int alarmRing = -1; // klingelnder Wecker
    uint32_t alarmStart = 0, alarmBeep = 0;
    uint16_t sosInSeen = 0; // zuletzt angezeigtes fremdes SOS
    bool sosInWasActive = false;
    void sosAlert();
    void sosAlertLive(uint32_t id);
    void navToLive(uint32_t id, const std::string &name);
    uint16_t liveSosSeen = 0;

    uint32_t mainDownAt = 0, auxDownAt = 0;
    bool holdHandled = false;
    int8_t pendingTap = -1;   // Doppelklick: wartender einfacher Druck (0 Haupt, 1 Zweit)
    uint32_t pendingAt = 0;
    void tap(uint8_t btn);   // kurzer Druck, ggf. Doppelklick erkennen
    uint32_t lastMinute = 0;
    int lastMsgCount = -1;
    int lastUnread = -1;
    uint8_t lastUiRev = 0;
    uint32_t lastNavSig = 0;
    uint32_t lastBarSig = 0;
    // Karte
    static constexpr uint8_t MAP_ZOOM_DEFAULT = 3; // 3 m/Pixel, Maßstab 150 m
    uint8_t mapZoom = MAP_ZOOM_DEFAULT, mapDir = 0;
    bool mapFree = false, mapPan = false, mapCourseUp = false;
    int32_t followLat = 0, followLon = 0;   // Mitte der Karte, wenn sie nicht immer folgt
    int32_t lastMapLat = 0, lastMapLon = 0; // eigene Position beim letzten Zeichnen
    int32_t mapLat = 0, mapLon = 0;
};

} // namespace ThinkKira

#endif
