#pragma once
#include <Arduino.h>
#include <FastLED.h>

/*
  To write an effect, inherit from this class.
  begin(leds, num_leds) — start; leds is the strip, num_leds is its length.
  update(value) — every frame; value is the encoder (speed or color).
*/

class Effect {
public:

  virtual ~Effect() {}
  virtual void begin(CRGB* leds, int num_leds) {}      // called when the effect starts
  virtual void update(uint16_t value) = 0;
  virtual void setPaletteMask(uint16_t mask) { (void)mask; }   // подмножество палитры (Neo); 0 — все цвета
  virtual void setAuroraColors(const CRGB colors[3], bool enabled) { (void)colors; (void)enabled; }   // свои цвета Aurora: главный, край, ядро
  virtual void setSingleColor(CRGB c, bool enabled) { (void)c; (void)enabled; }   // свой цвет Garland; false — тёплый золотой по умолчанию
};
