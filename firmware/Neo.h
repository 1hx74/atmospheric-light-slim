#pragma once
#include "Effect.h"
#include <FastLED.h>

// Neo: лента заливается первым цветом, потом вторым,
// затем гаснет по одному. Каждый цикл — случайная пара.
class Neo : public Effect {
public:
    void begin(CRGB* ledsArray, int num_leds) override {
        leds = ledsArray;
        numLeds = num_leds;
        maxColored = (int)(0.75f * num_leds);
        if (maxColored < 1) maxColored = 1;
        keepLit = num_leds * KEEP_LIT_PERCENT / 100;
        if (keepLit < 1) keepLit = 1;   // минимум 1
        fill_solid(leds, numLeds, CRGB::Black);
        startCycle();
        lastStep = millis();
    }

    void update(uint16_t value) override {
        if (numLeds <= 0) return;

        // один шаг раз в value/8 мс
        unsigned long now = millis();
        if (now - lastStep < (unsigned long)(value / 8)) return;
        lastStep = now;

        switch (phase) {
            case FIRST:
                // сначала перекрашиваем остатки, потом новые
                if (!replaceOld(firstColor) || !paintBlack(firstColor)) paintRandom(firstColor);
                colored++;   // считаем шаги
                if (colored >= maxColored) { phase = SECOND; colored = 0; }
                break;

            case SECOND:
                paintRandom(secondColor);
                colored++;
                if (colored >= maxColored) { phase = FADING; }
                break;

            case FADING:
                // новый цикл
                if (countLit() <= keepLit || !fadeNearest()) startCycle();
                break;
        }
    }

private:
    enum Phase { FIRST, SECOND, FADING };

    // при скольких % горящих начинать новый цикл
    static constexpr int KEEP_LIT_PERCENT = 7;

    // пары цветов (добавил/убрал — поправь PAIRS_COUNT)
    struct Pair { CRGB a, b; };
    static constexpr uint8_t PAIRS_COUNT = 10;
    const Pair pairs[PAIRS_COUNT] = {
        { CRGB(255,   0,   0), CRGB(  0,  60, 255) },   // красный    + синий
        { CRGB(255,  60,   0), CRGB( 50,   0, 255) },   // янтарный   + индиго
        { CRGB(255,  60,   0), CRGB(140,   0, 255) },   // янтарный   + фиолетовый
        { CRGB(255,  25,   0), CRGB(  0, 200, 255) },   // коралловый + бирюзовый
        { CRGB(255,  25,   0), CRGB(  0, 255,  60) },   // коралловый + изумрудный
        { CRGB(255,   0,  60), CRGB(  0, 200, 255) },   // малиновый  + бирюзовый
        { CRGB(255,   0,  60), CRGB( 90, 255,   0) },   // малиновый  + салатовый
        { CRGB(255,   0, 140), CRGB(  0,  60, 255) },   // розовый    + синий
        { CRGB(140,   0, 255), CRGB( 90, 255,   0) },   // фиолетовый + салатовый
        { CRGB(  0,  60, 255), CRGB( 90, 255,   0) },   // синий      + салатовый
    };

    CRGB* leds = nullptr;
    int numLeds = 0;
    int maxColored = 0;
    int keepLit = 0;
    int colored = 0;
    Phase phase = FIRST;
    CRGB firstColor;
    CRGB secondColor;
    CRGB lastColor = CRGB::Black;   // цвет остатков
    unsigned long lastStep = 0;

    // новый цикл: случайная пара и порядок
    void startCycle() {
        const Pair& p = pairs[random8(PAIRS_COUNT)];
        if (random8(2)) {
            firstColor  = p.a;
            secondColor = p.b;
        } else {
            firstColor  = p.b;
            secondColor = p.a;
        }
        // первый цвет не должен совпасть с остатками
        if (firstColor == lastColor) { CRGB t = firstColor; firstColor = secondColor; secondColor = t; }
        lastColor = secondColor;
        colored = 0;
        phase = FIRST;
    }

    // сколько горит
    int countLit() {
        int n = 0;
        for (int i = 0; i < numLeds; i++) if (leds[i]) n++;
        return n;
    }

    // красит случайный светодиод другого цвета
    bool paintRandom(const CRGB& color) {
        int candidates = 0;
        for (int i = 0; i < numLeds; i++) if (leds[i] != color) candidates++;
        if (candidates == 0) return false;

        int k = random(candidates);
        for (int i = 0; i < numLeds; i++) {
            if (leds[i] == color) continue;
            if (k-- == 0) { leds[i] = color; return true; }
        }
        return false;
    }

    // перекрашивает случайный остаток
    bool replaceOld(const CRGB& color) {
        int candidates = 0;
        for (int i = 0; i < numLeds; i++) if (leds[i] && leds[i] != color) candidates++;
        if (candidates == 0) return false;

        int k = random(candidates);
        for (int i = 0; i < numLeds; i++) {
            if (!leds[i] || leds[i] == color) continue;
            if (k-- == 0) { leds[i] = color; return true; }
        }
        return false;
    }

    // зажигает случайный чёрный
    bool paintBlack(const CRGB& color) {
        int candidates = 0;
        for (int i = 0; i < numLeds; i++) if (!leds[i]) candidates++;
        if (candidates == 0) return false;

        int k = random(candidates);
        for (int i = 0; i < numLeds; i++) {
            if (leds[i]) continue;
            if (k-- == 0) { leds[i] = color; return true; }
        }
        return false;
    }

    // гасит ближайший горящий к случайной точке
    bool fadeNearest() {
        int pos = random(numLeds);
        for (int d = 0; d < numLeds; d++) {
            int l = pos - d, r = pos + d;
            if (l >= 0 && leds[l])      { leds[l] = CRGB::Black; return true; }
            if (r < numLeds && leds[r]) { leds[r] = CRGB::Black; return true; }
        }
        return false;
    }
};
