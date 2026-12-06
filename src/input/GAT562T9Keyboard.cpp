// ThinkKira – T9-Tastatur des GAT562 30S T9
// Tastenlage (aus GAT-IoT-MeshCore): Reihen 0–2 = 1-9, Reihe 3 frei, Reihe 4 = * 0 #.
// Mehrfach drücken wie am alten Handy, lange halten = Sonderfunktion. Eigene DEL-Taste an GPIO.
// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#ifdef GAT562_T9_INT_PIN
#include "GAT562T9Keyboard.h"

#define _GAT_ROWS 5
#define _GAT_COLS 3
#define _GAT_NUM_KEYS 12
#define _GAT_LONG_PRESS 1500
#define _GAT_MULTI_TAP 750

using Key = TCA8418KeyboardBase::TCA8418Key;

static const uint8_t GATTapMod[_GAT_NUM_KEYS] = {13, 7, 7, 7, 7, 7, 9, 7, 9, 2, 2, 2};

static const unsigned char GATTapMap[_GAT_NUM_KEYS][13] = {
    {'.', ',', '?', '!', ':', ';', '-', '_', '/', '(', ')', '@', '1'}, // 1
    {'a', 'b', 'c', 'A', 'B', 'C', '2'},                                // 2
    {'d', 'e', 'f', 'D', 'E', 'F', '3'},                                // 3
    {'g', 'h', 'i', 'G', 'H', 'I', '4'},                                // 4
    {'j', 'k', 'l', 'J', 'K', 'L', '5'},                                // 5
    {'m', 'n', 'o', 'M', 'N', 'O', '6'},                                // 6
    {'p', 'q', 'r', 's', 'P', 'Q', 'R', 'S', '7'},                      // 7
    {'t', 'u', 'v', 'T', 'U', 'V', '8'},                                // 8
    {'w', 'x', 'y', 'z', 'W', 'X', 'Y', 'Z', '9'},                      // 9
    {'*', '+'},                                                         // *
    {' ', '0'},                                                         // 0
    {'#', '@'},                                                         // #
};

// lange halten: 1 = Zurück, 2/4/6/8 = Pfeile, 5 = OK, * = löschen, 0 = Senden-Ping, # = Bluetooth
static const unsigned char GATLongPressMap[_GAT_NUM_KEYS] = {
    Key::ESC, Key::UP, Key::NONE, Key::LEFT, Key::SELECT, Key::RIGHT, Key::NONE, Key::DOWN, Key::NONE,
    Key::BSP, Key::SEND_PING, Key::BT_TOGGLE,
};

GAT562T9Keyboard::GAT562T9Keyboard()
    : TCA8418KeyboardBase(_GAT_ROWS, _GAT_COLS), last_key(UINT8_MAX), next_key(UINT8_MAX), last_tap(0L), char_idx(0),
      tap_interval(0), should_backspace(false), del_down(false)
{
}

void GAT562T9Keyboard::reset()
{
    TCA8418KeyboardBase::reset();
#ifdef GAT562_DEL_PIN
    ::pinMode(GAT562_DEL_PIN, INPUT_PULLUP);
#endif
}

void GAT562T9Keyboard::trigger()
{
    TCA8418KeyboardBase::trigger();
#ifdef GAT562_DEL_PIN
    // DEL-Taste hängt nicht an der Matrix: beim Drücken (gegen GND) ein Zeichen löschen
    bool down = ::digitalRead(GAT562_DEL_PIN) == LOW;
    if (down && !del_down)
        queueEvent(BSP);
    del_down = down;
#endif
}

void GAT562T9Keyboard::pressed(uint8_t key)
{
    if (state == Init || state == Busy)
        return;
    int row = (key - 1) / 10;
    int col = (key - 1) % 10;
    if (key == 0 || row >= _GAT_ROWS || col >= _GAT_COLS || row == 3)
        return; // Reihe 3 ist nicht belegt
    next_key = (uint8_t)((row < 3 ? row : 3) * _GAT_COLS + col);

    state = Held;
    uint32_t now = millis();
    tap_interval = now - last_tap;
    if (tap_interval < 0) {
        last_tap = 0;
        state = Busy;
        return;
    }
    if (next_key != last_key || tap_interval > _GAT_MULTI_TAP) {
        char_idx = 0;
        should_backspace = false;
    } else {
        char_idx += 1;
        should_backspace = true;
    }
    last_key = next_key;
    last_tap = now;
}

void GAT562T9Keyboard::released()
{
    if (state != Held)
        return;
    if (last_key >= _GAT_NUM_KEYS) {
        last_key = UINT8_MAX;
        state = Idle;
        return;
    }
    uint32_t now = millis();
    int32_t held_interval = now - last_tap;
    last_tap = now;
#if defined(THINKKIRA_GAT) && !HAS_SCREEN
    // Kira-Oberfläche: Rohtasten. Kurz = '1'…'9', '*', '0', '#'; lang (0,7 s) = 'a' + Tastennummer (kbI2c lässt nur < 128 durch).
    // Mehrfach-Tippen macht die Oberfläche selbst (mit Vorschau).
    {
        static const char raw[_GAT_NUM_KEYS] = {'1', '2', '3', '4', '5', '6', '7', '8', '9', '*', '0', '#'};
        queueEvent(held_interval > 700 ? (uint8_t)('a' + last_key) : (uint8_t)raw[last_key]);
        last_key = UINT8_MAX;
        return;
    }
#endif
    if (held_interval > _GAT_LONG_PRESS) {
        if (GATLongPressMap[last_key] != Key::NONE)
            queueEvent(GATLongPressMap[last_key]);
        last_key = UINT8_MAX; // nach langem Druck neu anfangen
        return;
    }
    if (tap_interval < _GAT_MULTI_TAP && should_backspace)
        queueEvent(BSP);
    queueEvent(GATTapMap[last_key][(char_idx % GATTapMod[last_key])]);
}
#endif
