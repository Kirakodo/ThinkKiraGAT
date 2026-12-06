// ThinkKira – T9-Tastatur des GAT562 30S T9 (TCA8418, Matrix 5×3, Reihe 4 ungenutzt)
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "TCA8418KeyboardBase.h"

class GAT562T9Keyboard : public TCA8418KeyboardBase
{
  public:
    GAT562T9Keyboard();
    void reset(void) override;
    void trigger(void) override;

  protected:
    void pressed(uint8_t key) override;
    void released(void) override;

    uint8_t last_key;
    uint8_t next_key;
    uint32_t last_tap;
    uint8_t char_idx;
    int32_t tap_interval;
    bool should_backspace;
    bool del_down;
};
