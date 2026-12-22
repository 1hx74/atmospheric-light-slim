#pragma once
#include <Arduino.h>
#include "StaffEffect.h"

#define ANIM_COUNT  5

enum UIAnimation {
    LOAD_EFFECT = 0,
    DEMO_EFFECT = 1,
    MANUAL_EFFECT = 2,
    FAV_ADD_EFFECT = 3,
    FAV_REMOVE_EFFECT = 4
};

class UI {
public:
    UI(CRGB* leds, uint16_t numLeds, uint8_t* toShow);

    void update();
    void reset();     // сбросить очередь и текущую анимацию
    void setNumLeds(uint16_t n);

private:
    StaffEffect* anim[ANIM_COUNT];

    uint8_t* toShowUI;
    short idx;
    bool bPlay = false;
    StaffEffect* nowEffect;

    unsigned long startShow;
    unsigned long endShow;

    CRGB* leds;
    uint16_t numLeds;
};
