#pragma once
// Лёгкий контроллер WS2812B: SPI2 + GDMA (ESP-IDF driver/spi_master.h).
// Наследует CPixelLEDController<GRB>.
// Временной дизеринг по каждому диоду и каналу, режим зависит от числа диодов:
// яркость FastLED (8 бит) не применяется к пикселям заранее — сырые RGB из leds[]
// масштабируются 16-битным коэффициентом. Дизеринг включён всегда, на всей яркости (n <= 220):
// до 120 диодов — цикл из 3 кадров (0, 1/3 = 1:2, 2/3 = 2:1, 1);
// 121..220 — цикл из 2 кадров 1:1 (0, 1/2, 1); больше 220 — без дизеринга, округление.
// Ошибка между диодами не передаётся, соседние диоды и каналы лишь сдвинуты по фазе цикла.
// FastLED.setBrightness() остаётся множителем фейдов (StaffEffect, fadeOut, LoadAnim):
// итоговый масштаб = mScale16 * getBrightness() / mRefBrightness.
// Кодирование: SPI 2.5 МГц (400 нс/бит), 3 SPI-бита на бит WS2812 (1.2 мкс):
//   '0' = 0b100 (400 нс HIGH / 800 нс LOW), '1' = 0b110 (800 нс HIGH / 400 нс LOW).
#include <FastLED.h>
#include <Arduino.h>
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include <string.h>

class SpiWs2812Controller : public CPixelLEDController<GRB> {
 public:
  explicit SpiWs2812Controller(int dataPin) : mPin(dataPin) {}

  // scale16: 0..65535, 65535 = полная яркость (канал 255 без ослабления).
  // refBrightness: значение FastLED.getBrightness(), при котором действует полный scale16
  // (обычно gBrightness). Фейды, опускающие FastLED-яркость ниже ref, уменьшают масштаб пропорционально.
  void setScale16(uint16_t scale16, uint8_t refBrightness) {
    mScale16 = scale16;
    mRefBrightness = refBrightness ? refBrightness : 1;
  }

  // временной дизеринг можно выключить в веб-настройщике; тогда каналы округляются как обычно
  void setDitherEnabled(bool en) { mDitherEnabled = en; }

 protected:
  void init() FL_NO_EXCEPT override {
    spi_bus_config_t bus = {};
    bus.mosi_io_num = mPin;
    bus.miso_io_num = -1;
    bus.sclk_io_num = -1;   // такт нужен только внутри SPI, наружу не выводится
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 300 * 9 + 64;   // до MAX_LEDS = 300 без переинициализации
    bus.flags = 0;
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
      Serial.printf("[LED] spi_bus_initialize failed: %s\n", esp_err_to_name(err));
      return;
    }
    spi_device_interface_config_t dev = {};
    dev.clock_speed_hz = 2500000;
    dev.mode = 0;
    dev.spics_io_num = -1;
    dev.queue_size = 1;
    dev.flags = 0;
    err = spi_bus_add_device(SPI2_HOST, &dev, &mSpi);
    if (err != ESP_OK) {
      mSpi = nullptr;
      Serial.printf("[LED] spi_bus_add_device failed: %s\n", esp_err_to_name(err));
    }
  }

  void showPixels(PixelController<GRB>& pixels) FL_NO_EXCEPT override {
    if (!mSpi) return;
    const size_t n = (size_t)pixels.size();
    if (!ensureBuffer(n)) return;
    mFrame3 = (uint8_t)((mFrame3 + 1) % 3);
    mFrame2 ^= 1;

    // итоговый 16-битный масштаб с учётом фейдов через FastLED.setBrightness()
    uint32_t eff = mScale16;
    const uint8_t fb = FastLED.getBrightness();
    if (fb == 0) eff = 0;
    else if (fb < mRefBrightness) eff = (eff * fb + mRefBrightness / 2) / mRefBrightness;

    uint8_t* p = mBuf + kLeadZero;
    const size_t lim = n < kMaxLeds ? n : kMaxLeds;
    for (size_t i = 0; i < lim; i++) {
      // сырые каналы в порядке выдачи GRB (в leds[] лежит R,G,B), без 8-битного масштабирования FastLED
      const uint8_t raw0 = pixels.mData[1];
      const uint8_t raw1 = pixels.mData[0];
      const uint8_t raw2 = pixels.mData[2];
      encodeByte(ditherAuto(raw0, eff, i, 0, n), p); p += 3;
      encodeByte(ditherAuto(raw1, eff, i, 1, n), p); p += 3;
      encodeByte(ditherAuto(raw2, eff, i, 2, n), p); p += 3;
      pixels.advanceData();
    }
    for (size_t i = lim; i < n; i++) {   // сверх MAX_LEDS — без дизеринга, просто чёрный
      encodeByte(0, p); p += 3;
      encodeByte(0, p); p += 3;
      encodeByte(0, p); p += 3;
      pixels.advanceData();
    }
    memset(p, 0, kLatchZero);   // если число LED уменьшилось, хвост мог остаться данными

    spi_transaction_t t = {};
    t.length = (kLeadZero + n * 9 + kLatchZero) * 8;   // в битах
    t.tx_buffer = mBuf;
    esp_err_t err = spi_device_transmit(mSpi, &t);   // ждём конца: буфер один, гонок нет
    if (err != ESP_OK) Serial.printf("[LED] spi_device_transmit failed: %s\n", esp_err_to_name(err));
  }

 private:
  static constexpr size_t kMaxLeds = 300;    // MAX_LEDS в firmware.ino
  static constexpr size_t kLeadZero = 4;     // чистый LOW перед первым фронтом
  static constexpr size_t kLatchZero = 36;   // 36 * 8 * 400 нс = 115 мкс LOW (сброс > 50 мкс)

  static void encodeByte(uint8_t v, uint8_t* out) {
    uint32_t bits = 0;
    for (int i = 7; i >= 0; i--) bits = (bits << 3) | ((v & (1 << i)) ? 0b110u : 0b100u);
    out[0] = (uint8_t)(bits >> 16);
    out[1] = (uint8_t)(bits >> 8);
    out[2] = (uint8_t)bits;
  }

  static uint8_t rounded(uint32_t val) {
    return (uint8_t)min<uint32_t>(255, (val + 0x8000u) >> 16);
  }

  // выбор режима по числу диодов: чем длиннее лента, тем ниже FPS и частота мерцания.
  // Дизеринг работает всегда, на любой яркости; порога по яркости нет (n <= 220).
  // n <= 120 — цикл из 3 кадров (~70–125 Гц), n <= 220 — 1:1 из 2 кадров (~65–100 Гц),
  // n > 220 — без временного дизеринга, обычное округление (иначе было бы < 55 Гц).
  // Чёрный канал и выключенная лента — строго 0.
  uint8_t ditherAuto(uint8_t raw, uint32_t effScale16, size_t i, uint8_t c, size_t n) const {
    if (raw == 0 || effScale16 == 0) return 0;
    const uint32_t val = (uint32_t)raw * effScale16;
    if (!mDitherEnabled || n > 220) return rounded(val);
    if (n <= 120) return dither3(val, i, c);
    return dither2(val, i, c);
  }

  // цикл из 3 кадров: дробная часть округляется до 0, 1/3 (1:2), 2/3 (2:1) или 1
  uint8_t dither3(uint32_t val, size_t i, uint8_t c) const {
    const uint8_t base = (uint8_t)(val >> 16);
    const uint8_t up = (base < 255) ? (uint8_t)(base + 1) : 255;
    const uint16_t frac = (uint16_t)(val & 0xFFFFu);
    if (frac < 10923u) return base;                 // < 1/6 -> 0
    const uint8_t phase = (uint8_t)((mFrame3 + i + c) % 3);
    if (frac < 32768u) return (phase == 0) ? up : base;   // 1/6..3/6 -> 1/3 (1:2)
    if (frac < 54613u) return (phase != 0) ? up : base;   // 3/6..5/6 -> 2/3 (2:1)
    return up;                                     // >= 5/6 -> 1
  }

  // цикл из 2 кадров: 0.25..0.75 — строго 50/50 каждый кадр, остальное округляется
  uint8_t dither2(uint32_t val, size_t i, uint8_t c) const {
    const uint8_t base = (uint8_t)(val >> 16);
    const uint8_t up = (base < 255) ? (uint8_t)(base + 1) : 255;
    const uint16_t frac = (uint16_t)(val & 0xFFFFu);
    if (frac < 0x4000u) return base;          // < 0.25
    if (frac >= 0xC000u) return up;           // >= 0.75
    return ((mFrame2 + i + c) & 1u) ? up : base;   // 0.25..0.75: строго 50/50 каждый кадр
  }

  bool ensureBuffer(size_t n) {
    if (mBuf && n <= mCapLeds) return true;
    const size_t bytes = (kLeadZero + n * 9 + kLatchZero + 3) & ~(size_t)3;
    uint8_t* nb = (uint8_t*)heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!nb) {
      Serial.printf("[LED] DMA buffer alloc failed (%u bytes)\n", (unsigned)bytes);
      return false;
    }
    if (mBuf) heap_caps_free(mBuf);
    mBuf = nb;
    mCapLeds = n;
    memset(mBuf, 0, bytes);   // ведущие и хвостовые нули остаются нулями всегда
    return true;
  }

  int mPin;
  spi_device_handle_t mSpi = nullptr;
  uint8_t* mBuf = nullptr;
  size_t mCapLeds = 0;

  uint16_t mScale16 = 65535;
  uint8_t mRefBrightness = 255;
  uint8_t mFrame3 = 0;         // 0,1,2 — фаза 3-кадрового цикла, шаг на каждый showPixels()
  uint8_t mFrame2 = 0;         // 0,1 — фаза 2-кадрового цикла 1:1
  bool mDitherEnabled = true;  // выключается настройкой DITHER=0
};
