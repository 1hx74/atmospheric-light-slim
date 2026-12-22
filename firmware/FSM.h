#pragma once
#include <Arduino.h>
#include "Input.h"
#include "EffectSequence.h"
#include "Favorites.h"
#include "MatterInput.h"

#define DEMO_INTERVAL   30000

struct PackEntry { int idx; uint16_t value; };   // элемент подборки: эффект и его value

enum FSMState {
    LOAD,
    FAVORITE,
    MANUAL,
    DEMO
};

class FSM {
public:
    FSM(InputState* state, EffectSequence& seq, Effect*& currentEffect,
        CRGB* leds, uint16_t numLeds, uint8_t* toShowUI, Favorites& favorites);

    void update();
    FSMState getState() const;
    void setState(FSMState newState);
    bool isOn() const;
    void selectMode(uint8_t mode, const PackEntry* pack = nullptr, uint8_t packLen = 0);   // режим от хаба (MT_MODE_*)
    void setPower(bool on);   // выкл: update() не рисует; вкл: эффект стартует заново
    void setNumLeds(uint16_t n);
    uint8_t takeLocalReport();
    uint8_t mode() const;   // режим для сохранения: MT_MODE_FAV/DEMO/NY/HW/MANUAL, MT_MODE_NONE пока LOAD
    void restore(uint8_t mode, int idx, const PackEntry* pack, uint8_t packLen);   // состояние из NVS вместо LOAD   // режим для отчёта хабу после кнопки, иначе MT_MODE_NONE

private:
    FSMState fsmState;
    bool powered = true;

    InputState* state;
    EffectSequence& effectSequence;
    Effect*& nowEffect;
    CRGB* leds;
    uint16_t numLeds;
    uint8_t* toShowUI;
    Favorites& favorites;

    unsigned long demoLastSwitch = 0;
    uint16_t value = EFFECT_DEFAULT_VALUE;
    const PackEntry* pack = nullptr;   // nullptr — избранное, иначе подборка
    uint8_t packLen = 0;
    uint8_t packAt = 0;              // текущий элемент подборки
    uint8_t localReport = MT_MODE_NONE;
    uint8_t packMode = MT_MODE_FAV;  // подборка в FAVORITE: избранное / новый год / хеллоуин

    void selectEffect(Effect* e, int v = -1);   // v >= 0 — value подборки, иначе избранное / 512
    void toggleFavorite();
    bool selectPackAt(uint8_t i);
    bool selectNextFavorite();
};
