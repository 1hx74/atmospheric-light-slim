#pragma once
#include "Effect.h"
#include "Brightness.h"
#include <FastLED.h>
#include <math.h>

// Garland («Гирлянда»): косплей обычной одноцветной гирлянды с белой коробочкой на проводе.
// Три опорные точки и 15-секундный цикл между ними:
//   value 0            — просто горение: ровный свет всей ленты;
//   0 < value < 512    — цикл: ровное горение, затем целое число полных тактов строба всей лентой;
//   value 512          — строб всей лентой целиком (200 мс вкл / 200 мс выкл);
//   512 < value < 1023 — цикл: целое число полных тактов строба, затем плавное затухание/разгорание всей ленты;
//   value 1023         — плавность: вся лента плавно тухнет и разгорается, с паузами на полной яркости.
// Чем ближе value к 512, тем быстрее строб: полупериод от 500 мс (дальше от 512) до 200 мс (при 512).
// Длительность строба всегда кратна целому такту (2 * strobeHalfMs), чтобы ни одна вспышка не обрезалась.
// Цвет по умолчанию — янтарный из Vintage (255, 60, 10); mask == 1 — свой цвет.
class Garland : public Effect {
public:
    void setSingleColor(CRGB c, bool enabled) override {
        customOn = enabled;
        custom = c;
    }

    void begin(CRGB* ledsArray, int num_leds) override {
        leds = ledsArray;
        numLeds = num_leds;
        t0 = millis();
    }

    void update(uint16_t value) override {
        if (!leds || numLeds <= 0) return;
        const CRGB base = customOn ? custom : CRGB(255, 60, 10);
        const uint32_t now = millis() - t0;
        const uint32_t tc = now % CYCLE_MS;

        const float strobeFrac = (value <= 512)
            ? (value / 512.0f)
            : ((1023 - value) / 511.0f);

        // Полупериод строба: от 500 мс на краях до 200 мс при value == 512
        const uint32_t strobeHalfMs = (uint32_t)lroundf(
            STROBE_MAX_HALF_MS - strobeFrac * (STROBE_MAX_HALF_MS - STROBE_MIN_HALF_MS));
        const uint32_t periodMs = strobeHalfMs * 2u;

        // Округляем отрезок строба до целого числа полных тактов (OFF + ON),
        // чтобы ни одна вспышка или пауза не резалась на границе цикла
        uint32_t beats = (uint32_t)lroundf((strobeFrac * CYCLE_MS) / (float)periodMs);
        if (value > 0 && value < 1023 && beats < 1) beats = 1;
        uint32_t strobeDur = beats * periodMs;
        if (strobeDur > CYCLE_MS) strobeDur = (CYCLE_MS / periodMs) * periodMs;

        float all = 1.0f;          // яркость всей ленты (горение / плавность)
        bool flashOn = true;       // состояние строба (вкл/выкл)
        if (value == 0) {
            all = 1.0f;
        } else if (value < 512) {
            const uint32_t calmMs = CYCLE_MS - strobeDur;
            if (tc >= calmMs) {
                const uint32_t strobePos = tc - calmMs;
                // Начинаем с полного OFF (после ровного ON) и заканчиваем полным ON (в ровный ON)
                flashOn = ((strobePos / strobeHalfMs) & 1u) == 1u;
            }
        } else if (value == 512) {
            flashOn = ((now / strobeHalfMs) & 1u) == 0u;
        } else if (value < 1023) {
            if (tc < strobeDur) {
                // Начинаем с полного OFF (после дыхания на 1.0) и заканчиваем полным ON (в дыхание на 1.0)
                flashOn = ((tc / strobeHalfMs) & 1u) == 1u;
            } else {
                all = breath(tc - strobeDur, CYCLE_MS - strobeDur);
            }
        } else {
            all = breath(tc, CYCLE_MS);
        }

        const CRGB c = flashOn ? scaleColor(base, all) : CRGB(0, 0, 0);
        for (int i = 0; i < numLeds; i++) leds[i] = c;
    }

private:
    static const uint32_t CYCLE_MS = 15000;
    static const uint32_t STROBE_MAX_HALF_MS = 500;
    static const uint32_t STROBE_MIN_HALF_MS = 200;

    CRGB* leds = nullptr;
    int numLeds = 0;
    uint32_t t0 = 0;
    CRGB custom = CRGB(255, 60, 10);
    bool customOn = false;

    static float smooth(float x) {
        x = constrain(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    }

    // Плавность внутри отрезка dur мс: целое число «дыханий» по ~5 с.
    // Одно дыхание: пауза на полной яркости, плавно тухнет, плавно разгорается — начало и конец отрезка на полной яркости.
    static float breath(uint32_t pos, uint32_t dur) {
        if (dur == 0) return 1.0f;
        int n = (int)lroundf((float)dur / 5000.0f);
        if (n < 1) n = 1;
        float f = (float)pos / (float)dur * n;
        f -= floorf(f);
        float t = 1.0f;
        if (f < 0.25f) t = 1.0f;
        else if (f < 0.625f) t = 1.0f - smooth((f - 0.25f) / 0.375f);
        else t = smooth((f - 0.625f) / 0.375f);
        return t * t;   // перцептивно ровное затухание без застревания на самом низу
    }

    // Масштабирование с сохранением оттенка: учитываем и 8-битное квантование leds[] (где (3,1,0)/(2,1,0)
    // ломают соотношение R:G), и итоговую яркость gBrightness в драйвере (чтобы слабый канал не обнулялся
    // раньше сильного на последних тактах затухания). Ниже порога гасим все каналы разом.
    static CRGB scaleColor(const CRGB& base, float level) {
        if (level <= 0.0f) return CRGB(0, 0, 0);
        const uint8_t mx = max(base.r, max(base.g, base.b));
        if (mx == 0) return CRGB(0, 0, 0);
        uint8_t weakest = mx;
        const uint8_t ch[3] = {base.r, base.g, base.b};
        for (int k = 0; k < 3; k++)
            if (ch[k] > 0 && (uint16_t)ch[k] * 16u >= mx && ch[k] < weakest) weakest = ch[k];   // канал >= 1/16 максимума
        const float br = max<float>(gBrightness, 5.0f) / 255.0f;
        const float minRaw = 2.5f / weakest;               // в leds[] слабый канал >= 3 (без (2,1,0)-сдвига)
        const float minOut = 0.48f / (weakest * br);       // на ленте с учётом gBrightness выше порога дизеринга
        const float minLevel = min(0.45f, max(minRaw, minOut));
        if (level < minLevel) return CRGB(0, 0, 0);
        return CRGB((uint8_t)lroundf(base.r * level), (uint8_t)lroundf(base.g * level), (uint8_t)lroundf(base.b * level));
    }
};
