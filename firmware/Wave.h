#pragma once
#include "Effect.h"
#include <FastLED.h>
#include "Brightness.h"

class Wave : public Effect {
public:
    Wave() : leds(nullptr), numLeds(0), startMillis(0) {}

    void begin(CRGB* ledsArray, int num_leds) override {
        leds = ledsArray;
        numLeds = num_leds;
        startMillis = millis();
    }

    void update(uint16_t value) override {
        if (!leds) return;

        // плавная 16-битная фаза по времени, обновляется каждый кадр;
        // период тот же, что раньше: 256 шагов по 7 мс = 1792 мс
        const uint32_t now = millis();
        const uint16_t phase16 = (uint16_t)(((now - startMillis) % 1792UL) * 65536UL / 1792UL);

        uint8_t hue = map(value, 0, 1023, 0, 255); // цвет

        for (int i = 0; i < numLeds; i++) {
            // длина волны та же: (numLeds - 1 - i) * 16 в 8-битном угле = * 4096 в 16-битном
            const uint16_t angle = (uint16_t)((uint16_t)(numLeds - 1 - i) * 4096u + phase16);
            // sin16: -32768..32767 -> 0..65535 (sin16(0) = 0, как sin8(0) = 128)
            const uint16_t s = (uint16_t)((int32_t)sin16(angle) + 32768);

            // порог 60/255 -> 60 * 65535 / 255 = 15420; 0..50115 растягиваем до 0..65535
            const uint16_t w16 = (s > 15420u) ? (uint16_t)((uint32_t)(s - 15420u) * 65535u / (65535u - 15420u)) : 0;
            const uint8_t w = (uint8_t)((w16 + 128u) >> 8);
            if (w < 10) { leds[i] = CRGB::Black; continue; }   // хвост чисто гасим в чёрный

            // на очень малой общей яркости поднимаем низ волны, чтобы слабый канал хвоста
            // не падал ниже порога дизеринга 1/6, пока сильный ещё горит (циан становился зелёным)
            uint8_t floorV = (gBrightness < 24) ? (uint8_t)((24 - gBrightness) * 85 / 23) : 0;
            uint8_t v = floorV + (uint16_t)(w - 10) * (255 - floorV) / 245;

            // полный насыщенный цвет, затем масштаб: ненулевые каналы уменьшаются пропорционально
            CRGB c = CHSV(hue, 255, 255);
            c.nscale8_video(v);
            leds[i] = c;
        }
    }

private:
    CRGB* leds;
    int numLeds;
    uint32_t startMillis;
};
