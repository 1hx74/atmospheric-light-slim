#include "EffectSequence.h"
#include "Firefly.h"
#include "Bulbs.h"
#include "Wave.h"
#include "Vintage.h"
#include "Neo.h"
#include "Aurora.h"
#include "Garland.h"

EffectSequence::EffectSequence() {
    engines[EFF_FIREFLY] = new Firefly();
    engines[EFF_BULBS]   = new Bulbs();
    engines[EFF_WAVE]    = new Wave();
    engines[EFF_VINTAGE] = new Vintage();
    engines[EFF_NEO]     = new Neo();
    engines[EFF_AURORA]  = new Aurora();
    engines[EFF_GARLAND] = new Garland();
    list = nullptr;
    idx = 0;
}

void EffectSequence::clampIdx() {
    int n = count();
    if (n <= 0) idx = 0;
    else if (idx < 0 || idx >= n) idx = ((idx % n) + n) % n;
}

void EffectSequence::setList(const PresetList* l, int startIdx) {
    list = l;
    idx = startIdx;
    clampIdx();
}

Effect* EffectSequence::next() {
    int n = count();
    if (n > 0) idx = (idx + 1) % n;
    return current();
}

Effect* EffectSequence::prev() {
    int n = count();
    if (n > 0) idx = (idx <= 0 || idx >= n) ? n - 1 : idx - 1;
    return current();
}

Effect* EffectSequence::select(int i) {
    idx = i;
    clampIdx();
    return current();
}

Effect* EffectSequence::engine(uint8_t effectId) {
    return engines[effectId < EFF_COUNT ? effectId : 0];
}

Preset EffectSequence::currentPreset() const {
    if (!list || list->count == 0 || idx < 0 || idx >= list->count) return {EFF_FIREFLY, PRESET_DEFAULT_VALUE};
    Preset p = list->items[idx];
    if (p.effect >= EFF_COUNT) p.effect = 0;
    if (p.value > 1023) p.value = 1023;
    return p;
}

Effect* EffectSequence::current() {
    return engine(currentPreset().effect);
}

uint16_t EffectSequence::currentValue() const {
    return currentPreset().value;
}
