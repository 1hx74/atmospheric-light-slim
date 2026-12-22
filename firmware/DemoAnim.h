#pragma once
#include "StaffEffect.h"

class DemoAnim : public StaffEffect {
public:
    DemoAnim() {
        t_prepare = 200;                    // вход
        t_run     = t_segment * segments;   // 5 × 200 мс
        t_restore = 400;                    // выход
        t_margin  = 600;                    // запас для демо
    }

protected:
    static const int segments = 5;

    const unsigned long t_segment = 200;
    const unsigned long t_fade = 300;   // дольше t_segment: предыдущий сегмент ещё догорает

    // яркость сегмента 0..1 после segElapsed мс
    float segFade(unsigned long segElapsed) {
        float t = (float)segElapsed / t_fade;
        t = clamp(t, 0.0f, 1.0f);
        return 1.0f - t;
    }

    void processing(State &stateRef, CRGB* arr) override {
        unsigned long elapsed = runElapsed();

        if (finishIfDone(stateRef, elapsed)) return;

        int activeSeg = elapsed / t_segment;
        unsigned long segElapsed = elapsed % t_segment;

        fillAll(arr, CRGB::Black);

        for (int seg = 0; seg < segments; seg++) {
            float k = 0.0f;

            if (seg == activeSeg) {
                k = segFade(segElapsed);
            }
            else if (seg == activeSeg - 1) {
                k = segFade(segElapsed + t_segment);   // предыдущий догорает
            }

            CRGB c = dimmed(colorWhite, toScale(k));

            // границы сегмента при любой длине ленты
            int from = seg * num_leds / segments;
            int to   = (seg + 1) * num_leds / segments;
            for (int idx = from; idx < to; idx++) {
                arr[idx] = c;
            }
        }
    }
};
