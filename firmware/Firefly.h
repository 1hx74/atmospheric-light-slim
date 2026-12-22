#pragma once
#include "Effect.h"
#include <FastLED.h>

// Firefly: светлячки вспыхивают случайным цветом и плавно гаснут
class Firefly : public Effect {
public:
    Firefly() {}
    ~Firefly() { delete[] flies; }

    void begin(CRGB* ledsArray, int num_leds) override {
        leds = ledsArray;
        numLeds = num_leds;
        lastMillis = millis();

        delete[] flies;
        flies = new Fly[numLeds];
        for (int i = 0; i < numLeds; i++) flies[i] = Fly();
    }

    void update(uint16_t value) override {
        if (!leds || !flies) return;

        unsigned long now = millis();
        float dt = now - lastMillis;   // считаем каждый кадр
        lastMillis = now;
        if (dt > 100) dt = 100;

        // такт как раньше: 20..100 мс
        float tick = map(value, 0, 1023, 20, 100);
        float ticks = dt / tick;

        float fade = FADE * ticks;                          // спад за кадр
        float spawn = 1.0f - powf(1.0f - SPAWN, ticks);     // шанс вспышки за кадр

        for (int i = 0; i < numLeds; i++) {
            Fly& f = flies[i];

            // новая вспышка
            if (f.level <= 0 && random(10000) < spawn * 10000) {
                f.level = (50 + random(206)) / 255.0f;
                f.dark = random(DARK_CHANCE) == 0;   // пустышка: место занято, но не светит
                f.color = colors[random(COLORS)];
            }

            leds[i] = f.dark ? CRGB::Black : scaled(f.color, f.level);

            // гаснем, внизу обрываем, чтобы не было чужих оттенков
            f.level -= fade;
            if (f.level < CUT_LEVEL) f.level = 0;
        }
    }

private:
    struct Fly {
        CRGB color = CRGB::Black;
        float level = 0;   // яркость 0..1
        bool dark = false; // пустышка
    };

    CRGB* leds = nullptr;
    int numLeds = 0;
    Fly* flies = nullptr;
    unsigned long lastMillis = 0;

    static constexpr float FADE      = 15 / 255.0f;   // спад за такт
    static constexpr float SPAWN     = 0.15f;         // шанс вспышки за такт
    static constexpr float CUT_LEVEL = 0.06f;         // ниже — гасим
    static const int DARK_CHANCE = 7;                 // 1 из 7 вспышек — пустышка (не вся лента горит)

    static const int COLORS = 6;
    const CRGB colors[COLORS] = {
        CRGB(0, 100, 255),     // синий
        CRGB(255, 50, 200),    // неон-розовый
        CRGB(255, 150, 50),    // бежево-оранжевый
        CRGB(150, 50, 255),    // фиолетовый
        CRGB(50, 255, 200),    // бирюзовый
        CRGB(255, 50, 150)     // маджента
    };

    // цвет × яркость с округлением
    CRGB scaled(const CRGB& c, float s) {
        if (s <= 0) return CRGB::Black;
        return CRGB((uint8_t)(c.r * s + 0.5f),
                    (uint8_t)(c.g * s + 0.5f),
                    (uint8_t)(c.b * s + 0.5f));
    }
};
