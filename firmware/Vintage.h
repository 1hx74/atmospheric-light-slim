#pragma once
#include "Effect.h"
#include "Brightness.h"

// Vintage: ретро-гирлянда из маленьких ламп.
// Раз в 0.5–2 с часть ламп загорается, остальные гаснут.
class Vintage : public Effect {
public:
    Vintage() {}

    ~Vintage() {
        delete[] lamps;
    }

    void begin(CRGB* leds, int num_leds) override {
        this->leds = leds;
        this->num_leds = num_leds;

        delete[] lamps;
        lamps = new Lamp[num_leds];

        for (int i = 0; i < num_leds; i++) {
            lamps[i] = Lamp();
        }

        relayInterval = chooseRelayInterval();
        lastRelayTime = millis() - relayInterval;
        lastFrame = millis();
    }

    void update(uint16_t value) override {
        unsigned long now = millis();

        if (now - lastRelayTime > relayInterval) {
            lastRelayTime = now;
            relayInterval = chooseRelayInterval();
            relay();
        }

        // время с прошлого кадра
        unsigned long dt = now - lastFrame;
        lastFrame = now;
        if (dt > 100) dt = 100;

        for (int i = 0; i < num_leds; i++) {
            stepLamp(lamps[i], dt);
            leds[i] = lampColor(lamps[i]);
        }
    }

private:
    // Одна лампа
    struct Lamp {
        int8_t colorIdx  = -1;   // текущий цвет
        int8_t targetIdx = -1;   // нужный цвет (-1 — погасить)
        float  level     = 0;    // яркость 0..1
        float  target    = 0;    // нужная яркость
        float  flash     = 0;    // вспышка при включении
        CRGB   from;             // старый цвет при смене
        float  mix       = 1;    // 0 — старый цвет, 1 — новый
    };

    CRGB* leds = nullptr;
    int num_leds = 0;
    Lamp* lamps = nullptr;

    unsigned long lastRelayTime = 0;
    unsigned long relayInterval = 0;
    unsigned long lastFrame = 0;

    static constexpr float RISE_TAU  = 35.0f;   // скорость разгорания, мс
    static constexpr float FLASH     = 0.15f;   // сила вспышки при включении (0 — нет)
    static constexpr float FLASH_TAU = 70.0f;   // длина вспышки, мс
    static constexpr float FALL_POW  = 1.78f;   // форма затухания
    static constexpr float FALL_TAU  = 18.0f;   // скорость затухания, мс (больше — медленнее)
    static constexpr float CUT_LEVEL = 0.18f;   // ниже этой яркости лампа обрывается
    static constexpr float CUT_MS    = 30.0f;   // длина обрыва, мс
    static constexpr float SWAP_MS   = 90.0f;   // смена цвета у горящей лампы, мс

    CRGB color[4] = {
        CRGB(255, 60, 10),   // янтарный
        CRGB(40, 160, 60),   // ламповый зелёный
        CRGB(25, 50, 180),   // приглушённый синий
        CRGB(255, 10, 5)     // красный
    };

    // На низкой яркости мелкие подмесы (B у янтарного, G и B у красного)
    // плавно гасятся, чтобы цвет не расслаивался; от gBrightness 22 — исходные цвета
    CRGB effectiveColor(int8_t idx) const {
        float tint;
        if (gBrightness >= 22) tint = 1.0f;
        else if (gBrightness <= 10) tint = 0.0f;
        else tint = (float)(gBrightness - 10) / 12.0f;

        if (idx == 0) return CRGB(255, 60, (uint8_t)(10.0f * tint + 0.5f));
        if (idx == 3) return CRGB(255, (uint8_t)(10.0f * tint + 0.5f), (uint8_t)(5.0f * tint + 0.5f));
        return color[idx];
    }

    // выбор ламп
    void relay() {
        int minUsual = num_leds * 27 / 100;
        int maxUsual = num_leds * 38 / 100;

        int numOn;
        if (random(100) < 10) {
            numOn = min((int)random(2, 5), num_leds);   // редко 2–4 лампы
        } else {
            numOn = random(minUsual, maxUsual + 1);    // обычно 27–38%
        }

        // 17% горящих остаются
        int count = 0;
        for (int i = 0; i < num_leds; i++) {
            bool keep = lamps[i].targetIdx >= 0 && random(100) < 17;
            if (!keep) lamps[i].targetIdx = -1;
            else count++;
        }

        // добавляем новые
        for (int tries = 0; count < numOn && tries < num_leds * 4; tries++) {
            int i = random(0, num_leds);
            if (lamps[i].targetIdx >= 0) continue;

            // не тот же цвет, что у соседа
            int colorIndex;
            for (int t = 0; ; t++) {
                colorIndex = chooseColorIndex();
                if (!sameNeighborColor(i, colorIndex) || t >= 2) break;
            }

            lamps[i].targetIdx = colorIndex;
            lamps[i].target = levelValue(chooseLevel());
            count++;
        }

        // остальные гасим
        for (int i = 0; i < num_leds; i++) {
            if (lamps[i].targetIdx < 0) lamps[i].target = 0;
        }
    }

    // шаг яркости и цвета одной лампы
    void stepLamp(Lamp& L, unsigned long dt) {
        float goal = L.target;

        // новый цвет: горящая лампа плавно перетекает в него
        if (L.targetIdx >= 0 && L.targetIdx != L.colorIdx) {
            if (L.level > 0 && L.colorIdx >= 0) {
                L.from = baseColor(L);
                L.mix = 0;
            } else {
                L.mix = 1;
            }
            L.colorIdx = L.targetIdx;
        }
        if (L.mix < 1) {
            L.mix += (float)dt / SWAP_MS;
            if (L.mix > 1) L.mix = 1;
        }

        if (L.level < goal) {
            if (L.level <= 0) L.flash = FLASH;          // вспышка при включении
            L.level = goal + (L.level - goal) * expf(-(float)dt / RISE_TAU);
            if (goal - L.level < 0.002f) L.level = goal;
        } else if (L.level > goal) {
            if (goal == 0 && L.level <= CUT_LEVEL) {
                // обрыв
                L.level -= CUT_LEVEL * (float)dt / CUT_MS;
                if (L.level < 0) L.level = 0;
            } else {
                // затухание
                float x = L.level - goal;
                const float a = FALL_POW - 1.0f;
                x = powf(powf(x, -a) + a * (float)dt / FALL_TAU, -1.0f / a);
                L.level = goal + x;
                if (L.level - goal < 0.002f) L.level = goal;
            }
        }

        L.flash *= expf(-(float)dt / FLASH_TAU);
        if (L.flash < 0.005f) L.flash = 0;
    }

    // цвет без яркости (при смене — смесь)
    CRGB baseColor(const Lamp& L) {
        const CRGB c = effectiveColor(L.colorIdx);
        if (L.mix >= 1) return c;
        return CRGB((uint8_t)(L.from.r + (c.r - L.from.r) * L.mix),
                    (uint8_t)(L.from.g + (c.g - L.from.g) * L.mix),
                    (uint8_t)(L.from.b + (c.b - L.from.b) * L.mix));
    }

    // итоговый цвет лампы
    CRGB lampColor(const Lamp& L) {
        if (L.colorIdx < 0 || L.level <= 0) return CRGB::Black;
        float s = L.level * (1.0f + L.flash);
        CRGB c = baseColor(L);
        return CRGB((uint8_t)min(255.0f, c.r * s + 0.5f),
                    (uint8_t)min(255.0f, c.g * s + 0.5f),
                    (uint8_t)min(255.0f, c.b * s + 0.5f));
    }

    // три уровня яркости
    float levelValue(int level) {
        float norm = (level + 1) / 3.0f;
        return pow(norm, 1.0f / 2.2f);
    }

    int chooseLevel() {
        int r = random(100);
        if (r < 20) return 0;        // тусклая
        else if (r < 50) return 1;   // средняя
        else return 2;               // яркая
    }

    const int relayTimes[7] = {500, 750, 1000, 1250, 1500, 1750, 2000};
    const int relayWeights[7] = {1, 3, 5, 5, 5, 3, 1};
    const int relayWeightSum = 23;

    int chooseRelayInterval() {
        int r = random(relayWeightSum);
        int sum = 0;
        for (int i = 0; i < 7; i++) {
            sum += relayWeights[i];
            if (r < sum) return relayTimes[i];
        }
        return relayTimes[3];
    }

    // распределение цветов
    const int colorWeights[4] = {
        8,  // янтарный
        2,  // зелёный
        3,  // синий
        7   // красный
    };
    const int colorWeightSum = 20;

    int chooseColorIndex() {
        int r = random(colorWeightSum);
        int sum = 0;
        for (int i = 0; i < 4; i++) {
            sum += colorWeights[i];
            if (r < sum) return i;
        }
        return 0;
    }

    // у соседей тот же цвет?
    bool sameNeighborColor(int index, int colorIndex) {
        if (index > 0 && lamps[index - 1].targetIdx == colorIndex) return true;
        if (index < num_leds - 1 && lamps[index + 1].targetIdx == colorIndex) return true;
        return false;
    }
};
