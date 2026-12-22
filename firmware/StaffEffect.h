#pragma once
#include "Effect.h"
#include <Arduino.h>
#include <FastLED.h>
#include "Brightness.h"

/*
  StaffEffect — base for service animations (loading, favorites, demo, manual).

  Lifecycle:
    begin() — reset timers, state = START, then child's onBegin().
    START   — prepare(): fade out old frame over t_prepare, clear strip -> RUN.
    RUN     — processing(): child draws; after t_run sets state = END.
    END     — restore(): bring brightness back over t_restore.
              Never leaves END by itself: FSM removes it by getTime().

  To write your own animation:
    - set t_run in constructor (optionally t_prepare / t_restore / t_margin);
    - implement processing(): runElapsed() -> finishIfDone() -> draw;
    - onBegin() — optional custom reset on start;
    - override prepare() if default fade doesn't fit (see LoadAnim).

  StaffEffect owns brightness and dither; child only touches leds.
*/

class StaffEffect : public Effect {
public:
    // Полная длительность, мс. Потомки не переопределяют: задают тайминги в конструкторе.
    virtual unsigned long getTime() {
        return t_prepare + t_run + t_restore + t_margin;
    }

    // Старт: лента и её длина; яркость фейдов — gBrightness
    void begin(CRGB* _leds, int _num_leds) override {
        leds = _leds;
        num_leds = _num_leds;
        restoreStart = 0;
        prepareStart = 0;
        runStart = 0;
        state = START;
        onBegin();
    }

    // Каждый кадр; value служебным эффектам не нужен
    void update(uint16_t value) override {
        switch (state) {
            case START:
                prepare(state, leds);
                break;
            case RUN:
                processing(state, leds);
                // закончился в этом кадре — сразу restore, без вспышки
                if (state == END) restore(state, leds);
                break;
            case END:
                restore(state, leds);
                break;
        }
    }

protected:
    CRGB* leds = nullptr;
    int num_leds = 0;

    enum State { START, RUN, END };
    State state = START;

    // цвета на 80% (255 * 0.8 = 204)
    const CRGB colorWhite  = CRGB(204, 204, 204);
    const CRGB colorCherry = CRGB(204, 0, 5);

    // вне фейдов dither как в setup() (0); на fade in/out — BINARY_DITHER
    static const uint8_t kIdleDither = DISABLE_DITHER;

    unsigned long t_prepare = 200;   // затухание предыдущей картинки
    unsigned long t_run     = 0;     // сам эффект (задаёт потомок)
    unsigned long t_restore = 200;   // проявление после эффекта
    unsigned long t_margin  = 100;   // запас на дребезг таймеров

    // старт фазы, мс; 0 — ещё не началась
    unsigned long prepareStart = 0;
    unsigned long runStart     = 0;
    unsigned long restoreStart = 0;

    uint8_t fadeDither = BINARY_DITHER;   // dither на время фейдов

    virtual void onBegin() {}        // хук в конце begin(), leds уже заданы

    // ---------- Время ----------

    // clamp в [lo, hi] (своё, без fl/clamp.h)
    template <typename T>
    static T clamp(T value, T lo, T hi) {
        if (value < lo) return lo;
        if (value > hi) return hi;
        return value;
    }

    // прогресс 0..1; duration=0 — сразу готово
    static float progress(unsigned long start, unsigned long duration) {
        if (duration == 0) return 1.0f;
        return clamp((float)(millis() - start) / duration, 0.0f, 1.0f);
    }

    // мс с начала RUN; первый вызов засекает старт
    unsigned long runElapsed() {
        unsigned long now = millis();
        if (runStart == 0) runStart = now;
        return now - runStart;
    }

    // если прошло t_run — переводит в END и возвращает true
    bool finishIfDone(State &stateRef, unsigned long elapsed) {
        if (elapsed >= t_run) {
            stateRef = END;
            return true;
        }
        return false;
    }

    // ---------- Яркость / цвет ----------

    // квадрат (gamma ~2): линейный спад глазу кажется резким
    virtual float ease(float t) {
        return t * t;
    }

    // доля 0..1 -> масштаб 0..255 для nscale8
    static uint8_t toScale(float k) {
        return (uint8_t)(255 * k);
    }

    // копия цвета, приглушённая до scale/256
    static CRGB dimmed(CRGB color, uint8_t scale) {
        color.nscale8(scale);
        return color;
    }

    // то же с 16-битным масштабом (0..65535) и округлением
    static CRGB dimmed16(CRGB color, uint16_t scale) {
        color.r = (uint8_t)(((uint32_t)color.r * scale + 32767) / 65535);
        color.g = (uint8_t)(((uint32_t)color.g * scale + 32767) / 65535);
        color.b = (uint8_t)(((uint32_t)color.b * scale + 32767) / 65535);
        return color;
    }

    void fillAll(CRGB* arr, const CRGB &color) {
        for (int i = 0; i < num_leds; i++) arr[i] = color;
    }

    void fillAll(CRGB* arr, const CRGB &color, uint8_t scale) {
        fillAll(arr, dimmed(color, scale));
    }

    // огибающая удара 0..peak: нарост ease-out, спад квадратичный
    static uint8_t beatEnvelope(unsigned long t, unsigned long rise, unsigned long len, uint8_t peak) {
        if (t >= len) return 0;

        uint32_t f;
        if (t < rise) {
            uint32_t x = t * 255 / rise;                  // 0..255
            f = x * (510 - x) / 255;                      // 2x - x^2
        } else {
            uint32_t x = (len - t) * 255 / (len - rise);  // 255..0
            f = x * x / 255;
        }
        return (uint8_t)(peak * f / 255);
    }

    // шаг фейда яркости. fadeIn=false: max->0, true: 0->max. На время фейда — BINARY_DITHER.
    float fadeStep(unsigned long &startRef, unsigned long duration, bool fadeIn) {
        if (startRef == 0) {
            startRef = millis();
        }
        float t = progress(startRef, duration);
        FastLED.setDither(fadeDither);
        FastLED.setBrightness((uint8_t)(gBrightness * ease(fadeIn ? t : 1.0f - t)));

        if (t >= 1.0f) {
            FastLED.setBrightness(gBrightness);
            FastLED.setDither(kIdleDither);
        }
        return t;
    }

    // ---------- Фазы ----------

    // START: затухание старой картинки, затем чистая лента и переход в RUN
    virtual void prepare(State &stateRef, CRGB* arr) {
        if (fadeStep(prepareStart, t_prepare, false) >= 1.0f) {
            fill_solid(arr, num_leds, CRGB::Black);
            stateRef = RUN;
        }
    }

    // RUN: сам эффект. Обязателен у потомка; по окончании ставит stateRef = END
    virtual void processing(State &stateRef, CRGB* arr) = 0;

    // END: плавное проявление после эффекта
    void restore(State &stateRef, CRGB* arr) {
        fadeStep(restoreStart, t_restore, true);
    }
};
