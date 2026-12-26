#pragma once
#include "Effect.h"
#include <FastLED.h>

// Aurora: северное сияние / лава-лампа — капли на inoise8, крутилка выбирает тройку цветов
class Aurora : public Effect {
public:
    ~Aurora() { delete[] nz; }

    // свои цвета (главный, край, ядро) вместо палитры по value
    void setAuroraColors(const CRGB colors[3], bool enabled) override {
        customOn = enabled;
        for (int k = 0; k < 3; k++) custom[k] = colors[k];
    }

    void begin(CRGB* ledsArray, int num_leds) override {
        leds = ledsArray;
        numLeds = num_leds;
        delete[] nz;
        nz = new Nz[numLeds];
        fresh = true;
        lastMillis = millis();
    }

    void update(uint16_t value) override {
        if (!leds || !nz) return;

        uint32_t now = millis();
        float dt = now - lastMillis;
        lastMillis = now;
        float aNoise = 1.0f - expf(-dt / NOISE_TAU_MS);

        // плавная смена цветов при повороте
        if (fresh) pos = value;
        else pos += (value - pos) * (1.0f - expf(-dt / COLOR_TAU_MS));

        CRGB c[3], d[3];   // основная и вторая тройка
        if (customOn) {
            for (int k = 0; k < 3; k++) c[k] = d[k] = custom[k];
        } else {
            palette(pos, c, d);
        }

        // время 16 бит: шум периодичен, на переполнении стыка нет
        uint16_t upA = now / 16, upB = now / 20;    // сдвиг слоёв навстречу
        uint16_t mA  = now / 14, mB  = now / 18;    // эволюция капель
        uint16_t mixX = now / 30, mixT = now / 14;  // перетекание цвета

        for (int i = 0; i < numLeds; i++) {
            // капли: два слоя плывут навстречу и сливаются (max)
            float n = max(inoise8(i * 14 + upA, mA), inoise8(i * 19 - upB, mB + 30000));
            float m = inoise8(i * 10 - mixX, mixT + 40000);
            float w = inoise8(i * 16 - now / 30, now / 20 + 50000);   // где вторая тройка

            // сглаживаем 8-битные ступени шума
            Nz& z = nz[i];
            if (fresh) { z.n = n; z.m = m; z.w = w; }
            else { z.n += (n - z.n) * aNoise; z.m += (m - z.m) * aNoise; z.w += (w - z.w) * aNoise; }

            float lvl = constrain((z.n - DARK) / (BRIGHT - DARK), 0.0f, 1.0f);
            uint32_t k = FLOOR + (uint32_t)(lvl * lvl * (65535 - FLOOR));   // квадрат — мягкие края

            // края капель — краевой цвет, середина — главный, ядро — ядро
            int mix = constrain((int)((z.m - 72) * 255 / 112 + (lvl - 0.5f) * 110), 0, 255);
            CRGB col = mix < 128 ? blend(c[1], c[0], mix * 2) : blend(c[0], c[2], (mix - 128) * 2);
            CRGB alt = mix < 128 ? blend(d[1], d[0], mix * 2) : blend(d[0], d[2], (mix - 128) * 2);
            col = blend(col, alt, constrain((int)((z.w - 100) * 255 / 56), 0, 255));   // переплетение двух троек

            leds[i] = CRGB((col.r * k + 32768) >> 16, (col.g * k + 32768) >> 16, (col.b * k + 32768) >> 16);
        }
        fresh = false;
    }

private:
    struct Nz { float n, m, w; };

    CRGB* leds = nullptr;
    int numLeds = 0;
    Nz* nz = nullptr;
    bool fresh = true;
    float pos = 0;
    uint32_t lastMillis = 0;
    bool customOn = false;
    CRGB custom[3];

    static constexpr float COLOR_TAU_MS = 300;   // сглаживание крутилки
    static constexpr float NOISE_TAU_MS = 50;    // сглаживание шума
    static constexpr float DARK   = 110;         // ниже — провал
    static constexpr float BRIGHT = 200;         // выше — полная яркость
    static const uint32_t FLOOR = 600;           // остаточное свечение провалов (из 65535)

    // главный, край, ядро
    struct Tri { uint16_t at; uint8_t c[3][3]; };
    static const int TRIS = 6;
    const Tri tris[TRIS] = {
        {    0, {{  0,  84, 255}, {  0,  66, 207}, {166, 250, 254}}},   // мороз: синий, глубокий синий, ледяной циан
        {  205, {{ 18, 183,   9}, {191,  47, 224}, {  9, 248, 232}}},   // сияние: зелёный, фиолетовый, бирюзовый
        {  410, {{ 60,   0, 255}, { 25,   0, 190}, {100,   0, 255}}},   // сумерки: индиго, тёмный индиго, фиолет
        {  614, {{160,   0, 110}, {100,   0,  85}, {255,   0, 146}}},   // слива: слива, тёмная слива, яркая маджента
        {  819, {{220,  28,   0}, {140,   8,   0}, {255,  45,   0}}},   // медь: медь, тёмная медь, красная медь
        { 1023, {{255,  40,   0}, {180,   5,   0}, {255,  75,   0}}},   // лава: красно-оранжевый, тёмно-красный, оранжевое ядро
    };

    // тройки для позиции крутилки: смешивание соседних в RGB
    void palette(float p, CRGB* out, CRGB* out2) {
        int j = 0;
        while (j < TRIS - 2 && p > tris[j + 1].at) j++;
        const Tri& a = tris[j];
        const Tri& b = tris[j + 1];
        float f = constrain((p - a.at) / (b.at - a.at), 0.0f, 1.0f);
        for (int k = 0; k < 3; k++)
            for (int ch = 0; ch < 3; ch++) {
                out[k][ch] = lroundf(a.c[k][ch] + (b.c[k][ch] - a.c[k][ch]) * f);
                out2[k][ch] = out[k][ch];
            }
    }
};
