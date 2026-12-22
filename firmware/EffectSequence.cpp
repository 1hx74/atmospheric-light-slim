#include "EffectSequence.h"
#include "Firefly.h"
#include "Bulbs.h"
#include "Wave.h"
#include "Vintage.h"
#include "Neo.h"
#include "Aurora.h"

EffectSequence::EffectSequence() {
    sequence[0] = new Firefly();
    sequence[1] = new Bulbs();
    sequence[2] = new Wave();
    sequence[3] = new Vintage();
    sequence[4] = new Neo();
    sequence[5] = new Aurora();
    idx = 0;
}

Effect* EffectSequence::next() {
    idx = (idx + 1) % EFFECT_COUNT;
    return sequence[idx];
}

Effect* EffectSequence::prev() {
    idx = (idx == 0) ? EFFECT_COUNT - 1 : idx - 1;
    return sequence[idx];
}

Effect* EffectSequence::select(int i) {
    idx = constrain(i, 0, EFFECT_COUNT - 1);
    return sequence[idx];
}

Effect* EffectSequence::current() {
    return sequence[idx];
}
