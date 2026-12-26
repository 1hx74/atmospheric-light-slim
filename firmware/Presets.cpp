#include "Presets.h"
#include <Preferences.h>
#include <string.h>

#define PRESETS_NAMESPACE "presets"
#define NEO_PAIRS_KEY     "neopairs"
#define PRESETS_BLOB_VER  4   // v1 — без mask (3 байта), v2 — с mask (5 байт), v3 — как v2 + 9 байт своих цветов у Aurora с mask == 1,
                              // v4 — как v3 + 3 байта своего цвета у Garland с mask == 1

// сколько байт своих цветов дописано после записи пресета
static size_t extraBytes(uint8_t ver, const Preset& p) {
    if (ver >= 3 && presetAuroraCustom(p)) return 9;
    if (ver >= 4 && presetGarlandCustom(p)) return 3;
    return 0;
}

static const char* const KEYS[PL_COUNT] = {"main", "ny", "hw", "fav"};

static void setDefaults(PresetList& l, const Preset* src, size_t n) {
    l.count = 0;
    for (size_t i = 0; i < n && l.count < MAX_PRESETS; i++)
        if (presetValid(src[i])) l.items[l.count++] = src[i];
}

// блоб: [ver, count, записи...]; запись v1: effect, value lo, hi; v2: + mask lo, hi
static bool readBlob(Preferences& p, const char* key, PresetList& l) {
    uint8_t buf[2 + MAX_PRESETS * 14];
    size_t len = p.getBytesLength(key);
    if (len < 2 || len > sizeof(buf) || p.getBytes(key, buf, len) != len) return false;
    uint8_t ver = buf[0], n = buf[1];
    if (ver < 1 || ver > PRESETS_BLOB_VER || n > MAX_PRESETS) return false;
    size_t rec = ver == 1 ? 3 : 5;
    if (ver <= 2 && len != 2 + n * rec) return false;
    if (ver >= 3 && (len < 2 + n * rec || len > 2 + n * (rec + 9))) return false;
    Preset tmp[MAX_PRESETS];
    size_t pos = 2;
    for (uint8_t i = 0; i < n; i++) {
        if (pos + rec > len) return false;
        const uint8_t* r = buf + pos;
        pos += rec;
        tmp[i] = Preset{r[0], (uint16_t)(r[1] | (r[2] << 8)), (uint16_t)(rec == 5 ? (r[3] | (r[4] << 8)) : 0)};
        size_t extra = extraBytes(ver, tmp[i]);
        if (extra) {
            if (pos + extra > len) return false;
            for (size_t k = 0; k < extra / 3; k++)
                tmp[i].colors[k] = ((uint32_t)buf[pos + k * 3] << 16) | ((uint32_t)buf[pos + k * 3 + 1] << 8) | buf[pos + k * 3 + 2];
            pos += extra;
        }
        if (!presetValid(tmp[i])) return false;
    }
    if (pos != len) return false;
    l.count = n;
    for (uint8_t i = 0; i < n; i++) l.items[i] = tmp[i];
    return true;
}

// старое избранное: по одному value на эффект (NVS "staff", ключи f0..f5, 0 — нет)
static void migrateOldFavorites(PresetList& fav) {
    Preferences old;
    if (!old.begin("staff", true)) return;
    for (int i = 0; i < EFF_COUNT && fav.count < MAX_PRESETS; i++) {
        char key[4];
        snprintf(key, sizeof(key), "f%d", i);
        uint16_t v = old.getUShort(key, 0);
        if (v) fav.items[fav.count++] = {(uint8_t)i, (uint16_t)constrain(v, 1, 1023)};
    }
    old.end();
}

// свои пары Neo: [count, r1 g1 b1 r2 g2 b2 ...]
static void readNeoPairs(Preferences& p, NeoPair* out, uint8_t& count) {
    count = 0;
    uint8_t buf[1 + MAX_CUSTOM_NEO_PAIRS * 6];
    size_t len = p.getBytesLength(NEO_PAIRS_KEY);
    if (len < 1 || len > sizeof(buf) || p.getBytes(NEO_PAIRS_KEY, buf, len) != len) return;
    uint8_t n = buf[0];
    if (n > MAX_CUSTOM_NEO_PAIRS || len != (size_t)(1 + n * 6)) return;
    for (uint8_t i = 0; i < n; i++) {
        const uint8_t* r = buf + 1 + i * 6;
        out[i].c1 = ((uint32_t)r[0] << 16) | ((uint32_t)r[1] << 8) | r[2];
        out[i].c2 = ((uint32_t)r[3] << 16) | ((uint32_t)r[4] << 8) | r[5];
    }
    count = n;
}

bool PresetStore::setNeoPairs(const NeoPair* pairs, uint8_t count) {
    if (count > MAX_CUSTOM_NEO_PAIRS || (count && !pairs)) return false;
    uint8_t buf[1 + MAX_CUSTOM_NEO_PAIRS * 6];
    buf[0] = count;
    for (uint8_t i = 0; i < count; i++) {
        uint8_t* r = buf + 1 + i * 6;
        r[0] = pairs[i].c1 >> 16; r[1] = pairs[i].c1 >> 8; r[2] = pairs[i].c1 & 0xFF;
        r[3] = pairs[i].c2 >> 16; r[4] = pairs[i].c2 >> 8; r[5] = pairs[i].c2 & 0xFF;
    }
    Preferences p;
    if (!p.begin(PRESETS_NAMESPACE, false)) return false;
    bool ok = p.putBytes(NEO_PAIRS_KEY, buf, 1 + count * 6) == (size_t)(1 + count * 6);
    p.end();
    if (!ok) return false;
    for (uint8_t i = 0; i < count; i++) customNeo[i] = pairs[i];
    customNeoCount = count;
    return true;
}

void PresetStore::load() {
    setDefaults(lists[PL_MAIN], DEFAULT_MAIN, sizeof(DEFAULT_MAIN) / sizeof(DEFAULT_MAIN[0]));
    setDefaults(lists[PL_NY],   DEFAULT_NY,   sizeof(DEFAULT_NY) / sizeof(DEFAULT_NY[0]));
    setDefaults(lists[PL_HW],   DEFAULT_HW,   sizeof(DEFAULT_HW) / sizeof(DEFAULT_HW[0]));
    lists[PL_FAV].count = 0;
    customNeoCount = 0;

    Preferences p;
    if (!p.begin(PRESETS_NAMESPACE, true)) { migrateOldFavorites(lists[PL_FAV]); return; }
    for (uint8_t id = 0; id < PL_COUNT; id++) {
        PresetList tmp;
        if (readBlob(p, KEYS[id], tmp) && (tmp.count > 0 || id == PL_FAV)) lists[id] = tmp;
    }
    readNeoPairs(p, customNeo, customNeoCount);
    bool favStored = p.isKey(KEYS[PL_FAV]);
    p.end();
    if (!favStored) {
        migrateOldFavorites(lists[PL_FAV]);
        if (lists[PL_FAV].count) save(PL_FAV);
    }
}

bool PresetStore::save(PresetListId id) {
    if (id >= PL_COUNT) return false;
    const PresetList& l = lists[id];
    uint8_t buf[2 + MAX_PRESETS * 14];
    buf[0] = PRESETS_BLOB_VER;
    buf[1] = l.count;
    size_t pos = 2;
    for (uint8_t i = 0; i < l.count; i++) {
        const Preset& it = l.items[i];
        uint8_t* r = buf + pos;
        r[0] = it.effect;
        r[1] = it.value & 0xFF;
        r[2] = it.value >> 8;
        r[3] = it.mask & 0xFF;
        r[4] = it.mask >> 8;
        pos += 5;
        size_t extra = extraBytes(PRESETS_BLOB_VER, it);
        for (size_t k = 0; k < extra / 3; k++) {
            buf[pos + k * 3] = it.colors[k] >> 16; buf[pos + k * 3 + 1] = it.colors[k] >> 8; buf[pos + k * 3 + 2] = it.colors[k] & 0xFF;
        }
        pos += extra;
    }
    Preferences p;
    if (!p.begin(PRESETS_NAMESPACE, false)) return false;
    bool ok = p.putBytes(KEYS[id], buf, pos) == pos;
    p.end();
    return ok;
}

void PresetStore::resetDefaults() {
    setDefaults(lists[PL_MAIN], DEFAULT_MAIN, sizeof(DEFAULT_MAIN) / sizeof(DEFAULT_MAIN[0]));
    setDefaults(lists[PL_NY],   DEFAULT_NY,   sizeof(DEFAULT_NY) / sizeof(DEFAULT_NY[0]));
    setDefaults(lists[PL_HW],   DEFAULT_HW,   sizeof(DEFAULT_HW) / sizeof(DEFAULT_HW[0]));
    save(PL_MAIN);
    save(PL_NY);
    save(PL_HW);
}

int PresetStore::favIndexOf(const Preset& p) const {
    const PresetList& f = lists[PL_FAV];
    for (uint8_t i = 0; i < f.count; i++) if (presetSame(f.items[i], p)) return i;
    return -1;
}

bool PresetStore::addFav(const Preset& p) {
    PresetList& f = lists[PL_FAV];
    if (!presetValid(p) || favIndexOf(p) >= 0 || f.count >= MAX_PRESETS) return false;
    f.items[f.count++] = p;
    save(PL_FAV);
    return true;
}

bool PresetStore::removeFav(const Preset& p) {
    int at = favIndexOf(p);
    if (at < 0) return false;
    PresetList& f = lists[PL_FAV];
    for (int i = at; i + 1 < f.count; i++) f.items[i] = f.items[i + 1];
    f.count--;
    save(PL_FAV);
    return true;
}
