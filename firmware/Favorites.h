#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include "EffectSequence.h"   // EFFECT_COUNT

class Favorites {
public:
    void begin();
    bool     has(int idx) const;
    uint16_t get(int idx) const;           // 0 = не в избранном
    void     set(int idx, uint16_t value);
    void     remove(int idx);

private:
    uint16_t vals[EFFECT_COUNT] = {0};
    Preferences prefs;
    void save(int idx);
};
