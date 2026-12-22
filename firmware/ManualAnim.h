#pragma once
#include <Arduino.h>
#include <FastLED.h>
#include "StaffEffect.h"

// ManualAnim: бегущий след по ленте (переход в ручной режим)
class ManualAnim : public StaffEffect {
private:
    float trailLength = 2;          // длина хвоста, диодов
    float headLen = 0;              // длина мягкого нароста, диодов
    unsigned long runStartUs = 0;   // старт бега в micros
    bool runStarted = false;

public:
    ManualAnim() {
        t_prepare = 400;    // вход
        t_run     = 1200;   // сам эффект
        t_restore = 600;    // выход
    }

protected:
    // smoothstep: 0..1 с нулевой скоростью на концах
    static float smooth(float x) {
        x = clamp(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    }

    // яркость 0..1 на расстоянии d от яркого края (d<0 — нарост, d>=0 — хвост)
    float profile(float d) const {
        if (d < 0) return smooth(1.0f + d / headLen);
        if (d >= trailLength) return 0.0f;
        float s = 1.0f - d / trailLength;
        return s * s;
    }

    void processing(State &stateRef, CRGB* arr) override {
        unsigned long elapsed = runElapsed();
        if (!runStarted) {
            runStarted = true;
            runStartUs = micros();
        }
        if (finishIfDone(stateRef, elapsed)) return;

        FastLED.setDither(BINARY_DITHER);

        float t = clamp((float)(micros() - runStartUs) / (t_run * 1000.0f), 0.0f, 1.0f);

        // след въезжает из-за края и уезжает за край
        float from = -trailLength;
        float to   = num_leds + headLen;
        float pos  = from + t * (to - from);

        for (int i = 0; i < num_leds + trailLength; i++) {
            float k = profile(i - pos);
            if (num_leds - 1 - i >= 0){
            arr[num_leds - 1 - i] = dimmed16(colorWhite, (uint16_t)(k * 65535.0f + 0.5f));}
        }
    }

    void onBegin() override {
        trailLength = num_leds / 4;                     // четверть ленты
        if (trailLength < 1) trailLength = 1;
        headLen = trailLength / 3;                      // 4 диода при 50
        if (headLen < 1) headLen = 1;
        runStarted = false;
    }
};
