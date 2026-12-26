#pragma once
// Лёгкий контроллер WS2812B: SPI2 + GDMA (ESP-IDF driver/spi_master.h).
// Наследует CPixelLEDController<GRB>, поэтому яркость, дизеринг, коррекция цвета
// и лимит мощности FastLED работают как раньше.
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

    uint8_t* p = mBuf + kLeadZero;
    for (size_t i = 0; i < n; i++) {
      encodeByte(pixels.loadAndScale0(), p); p += 3;
      encodeByte(pixels.loadAndScale1(), p); p += 3;
      encodeByte(pixels.loadAndScale2(), p); p += 3;
      pixels.advanceData();
      pixels.stepDithering();
    }
    memset(p, 0, kLatchZero);   // если число LED уменьшилось, хвост мог остаться данными

    spi_transaction_t t = {};
    t.length = (kLeadZero + n * 9 + kLatchZero) * 8;   // в битах
    t.tx_buffer = mBuf;
    esp_err_t err = spi_device_transmit(mSpi, &t);   // ждём конца: буфер один, гонок нет
    if (err != ESP_OK) Serial.printf("[LED] spi_device_transmit failed: %s\n", esp_err_to_name(err));
  }

 private:
  static constexpr size_t kLeadZero = 4;     // чистый LOW перед первым фронтом
  static constexpr size_t kLatchZero = 36;   // 36 * 8 * 400 нс = 115 мкс LOW (сброс > 50 мкс)

  static void encodeByte(uint8_t v, uint8_t* out) {
    uint32_t bits = 0;
    for (int i = 7; i >= 0; i--) bits = (bits << 3) | ((v & (1 << i)) ? 0b110u : 0b100u);
    out[0] = (uint8_t)(bits >> 16);
    out[1] = (uint8_t)(bits >> 8);
    out[2] = (uint8_t)bits;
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
};
