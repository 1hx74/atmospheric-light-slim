#pragma once
#include "Effect.h"
#include "Presets.h"

// Плейлист: листает любой список пресетов {эффект, value}; 6 движков живут в единственном экземпляре
class EffectSequence {
  public:
    EffectSequence();
    void setList(const PresetList* list, int startIdx = 0);
    const PresetList* currentList() const { return list; }
    Effect* next();
    Effect* prev();
    Effect* select(int i);
    Effect* current();
    uint16_t currentValue() const;
    Preset currentPreset() const;
    int index() const { return idx; }
    int count() const { return list ? list->count : 0; }
    Effect* engine(uint8_t effectId);

  private:
    Effect* engines[EFF_COUNT];
    const PresetList* list;
    int idx;
    void clampIdx();
};
