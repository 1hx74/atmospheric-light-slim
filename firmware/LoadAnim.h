#pragma once
#include <Arduino.h>
#include <FastLED.h>
#include "StaffEffect.h"

class LoadAnim : public StaffEffect {
public:
    LoadAnim() {
        t_prepare = 0;      // prepare мгновенный
        t_run     = 0;      // RUN не используется
        t_restore = 1800;   // плавное появление
        fadeDither = DISABLE_DITHER;   // dither подсвечивает все тусклые пиксели разом (Wave): рывок на старте
    }

protected:
    float ease(float t) override {
        return t * t * sqrtf(t);
    }

    // сразу в темноту и к подъёму яркости
    void prepare(State &stateRef, CRGB* arr) override {
        FastLED.setBrightness(0);
        stateRef = END;
    }

    // чисто виртуальный метод; в RUN не попадаем
    void processing(State &stateRef, CRGB* arr) override {
        stateRef = END;
    }
};
