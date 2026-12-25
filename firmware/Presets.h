#pragma once
#include <Arduino.h>

// Базовые эффекты-движки (индексы те же, что были в очереди эффектов)
enum EffectId : uint8_t {
    EFF_FIREFLY = 0,
    EFF_BULBS   = 1,
    EFF_WAVE    = 2,
    EFF_VINTAGE = 3,
    EFF_NEO     = 4,
    EFF_AURORA  = 5,
    EFF_COUNT   = 6
};

#define PRESET_DEFAULT_VALUE 512
#define MAX_PRESETS          24   // на любой список
#define NEO_BUILTIN_PAIRS    10   // пары цветов Neo из Neo.h (биты 0..9 маски)
#define MAX_CUSTOM_NEO_PAIRS 6    // свои пары цветов Neo (биты 10..15 маски)

// Своя пара цветов Neo: c1, c2 — 0xRRGGBB
struct NeoPair {
    uint32_t c1;
    uint32_t c2;
};

// Пресет: эффект, его value (раньше value крутил энкодер: цвет или скорость)
// и маска палитры (Neo: бит i — пара цветов i; 0 — все цвета;
// Aurora: mask == 1 — свои цвета colors[3] = {главный, край, ядро} 0xRRGGBB, 0 — палитра по value)
struct Preset {
    uint8_t effect;
    uint16_t value;
    uint16_t mask = 0;
    uint32_t colors[3] = {0, 0, 0};
};

inline bool presetAuroraCustom(const Preset& p) { return p.effect == EFF_AURORA && p.mask == 1; }

// Список пресетов = плейлист для EffectSequence
struct PresetList {
    Preset items[MAX_PRESETS];
    uint8_t count;
};

enum PresetListId : uint8_t { PL_MAIN = 0, PL_NY, PL_HW, PL_FAV, PL_COUNT };

// ---------------------------------------------------------------------------
// Списки по умолчанию — правь здесь до прошивки.
// Формат: {эффект, value} или {эффект, value, mask}. value 0..1023.
//   Firefly — скорость (такт 20..100 мс), Bulbs — скорость (100..2000 мс), Neo — скорость (value/8 мс)
//   Wave — цвет (hue 0..255), Aurora — палитра (0 мороз … 512 медь … 870 золото … 1023 лава)
//   Vintage — value не влияет
// ---------------------------------------------------------------------------
static const Preset DEFAULT_MAIN[] = {
    {EFF_FIREFLY, 512},
    {EFF_BULBS,   512},
    {EFF_WAVE,    512},
    {EFF_VINTAGE, 512},
    {EFF_NEO,     512},
    {EFF_AURORA,  512},
};

static const Preset DEFAULT_NY[] = {
    {EFF_VINTAGE, 512},   // ретро-гирлянда
    {EFF_BULBS,   323},   // красный/оранжевый, ~700 мс
    {EFF_AURORA,  870},   // золото
    {EFF_AURORA,  512},   // медь
    {EFF_WAVE,    128},   // тёплый оранжевый
};

static const Preset DEFAULT_HW[] = {
    {EFF_AURORA, 1023},   // лава
    {EFF_WAVE,    771},   // фиолетовый
    {EFF_AURORA,  395},   // слива
    {EFF_BULBS,   753},   // красный/оранжевый, ~1500 мс
    {EFF_WAVE,    128},   // оранжевый
};

inline bool presetValid(const Preset& p) { return p.effect < EFF_COUNT && p.value <= 1023; }
inline bool presetSame(const Preset& a, const Preset& b) {
    if (a.effect != b.effect || a.value != b.value || a.mask != b.mask) return false;
    if (presetAuroraCustom(a))
        for (int i = 0; i < 3; i++) if (a.colors[i] != b.colors[i]) return false;
    return true;
}

// Все списки: в RAM, сохраняются в NVS "presets". Если в NVS ничего нет — берутся списки выше.
class PresetStore {
public:
    void load();
    bool save(PresetListId id);
    void resetDefaults();                  // main/ny/hw — к спискам выше (избранное не трогаем)
    PresetList& list(PresetListId id) { return lists[id < PL_COUNT ? id : PL_MAIN]; }
    const PresetList& list(PresetListId id) const { return lists[id < PL_COUNT ? id : PL_MAIN]; }

    int  favIndexOf(const Preset& p) const;   // позиция пресета в избранном, -1 если нет
    bool addFav(const Preset& p);             // false — уже есть или список полон
    bool removeFav(const Preset& p);

    // Свои пары цветов Neo (NVS "presets", ключ "neopairs")
    const NeoPair* neoPairs() const { return customNeo; }
    uint8_t neoPairCount() const { return customNeoCount; }
    bool setNeoPairs(const NeoPair* pairs, uint8_t count);   // count 0..MAX_CUSTOM_NEO_PAIRS, сохраняет в NVS

private:
    PresetList lists[PL_COUNT];
    NeoPair customNeo[MAX_CUSTOM_NEO_PAIRS];
    uint8_t customNeoCount = 0;
};
