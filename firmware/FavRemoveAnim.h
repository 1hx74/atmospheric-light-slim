#pragma once
#include "StaffEffect.h"

class FavRemoveAnim : public StaffEffect {
public:
    FavRemoveAnim() {
        t_run = t_beat * 2;     // два удара подряд
    }

protected:
    const unsigned long t_rise = 60;    // наростание
    const unsigned long t_beat = 350;   // один удар (наростание + затухание)

    const uint8_t peak = 255;

    void processing(State &stateRef, CRGB* arr) override {
        unsigned long el = runElapsed();
        if (finishIfDone(stateRef, el)) return;

        uint8_t v = beatEnvelope(el % t_beat, t_rise, t_beat, peak);
        fillAll(arr, colorCherry, v);
    }
};
