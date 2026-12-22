#include "Favorites.h"

#define FAV_NAMESPACE "staff"

void Favorites::begin() {
    prefs.begin(FAV_NAMESPACE, true);      // read-only
    for (int i = 0; i < EFFECT_COUNT; i++) {
        char key[8];
        snprintf(key, sizeof(key), "f%d", i);
        vals[i] = prefs.getUShort(key, 0);
    }
    prefs.end();
}

bool Favorites::has(int idx) const {
    return idx >= 0 && idx < EFFECT_COUNT && vals[idx] != 0;
}

uint16_t Favorites::get(int idx) const {
    return (idx >= 0 && idx < EFFECT_COUNT) ? vals[idx] : 0;
}

void Favorites::set(int idx, uint16_t value) {
    if (idx < 0 || idx >= EFFECT_COUNT) return;
    vals[idx] = constrain(value, 1, 1023);   // 0 зарезервирован
    save(idx);
}

void Favorites::remove(int idx) {
    if (idx < 0 || idx >= EFFECT_COUNT) return;
    vals[idx] = 0;
    save(idx);
}

void Favorites::save(int idx) {
    char key[8];
    snprintf(key, sizeof(key), "f%d", idx);
    prefs.begin(FAV_NAMESPACE, false);       // read-write
    prefs.putUShort(key, vals[idx]);
    prefs.end();
}