#pragma once
#include "Effect.h"

#define EFFECT_COUNT          6
#define EFFECT_DEFAULT_VALUE  512

class EffectSequence {
  public:
    EffectSequence();
    Effect* next();
    Effect* prev();
    Effect* select(int i);
    Effect* current();
    int index() const { return idx; }

  private:
    Effect* sequence[EFFECT_COUNT];
    int idx;
};