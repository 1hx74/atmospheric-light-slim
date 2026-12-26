#pragma once
#include <Arduino.h>
#include "Input.h"
#include "EffectSequence.h"
#include "Presets.h"
#include "MatterInput.h"

enum FSMState {
    LOAD,
    FAVORITE,
    MANUAL,
    DEMO
};

class FSM {
public:
    FSM(InputState* state, EffectSequence& seq, Effect*& currentEffect,
        CRGB* leds, uint16_t numLeds, uint8_t* toShowUI, PresetStore& presets);

    void update();
    FSMState getState() const;
    void setState(FSMState newState);
    bool isOn() const;
    void selectMode(uint8_t mode);   // режим от хаба (MT_MODE_*)
    void setPower(bool on);   // выкл: update() не рисует; вкл: эффект стартует заново
    void setNumLeds(uint16_t n);
    uint8_t takeLocalReport();
    uint8_t mode() const;   // режим для сохранения: MT_MODE_FAV/DEMO/NY/HW/MANUAL, MT_MODE_NONE пока LOAD
    void restore(uint8_t mode, int idx, bool idxIsEffect = false);   // состояние из NVS вместо LOAD; idxIsEffect — старый формат (индекс эффекта)
    int index() const { return effectSequence.index(); }   // позиция в текущем плейлисте (для NVS)
    Preset currentPreset() const;   // то, что сейчас показывается
    uint8_t colorSlot() const;      // слот цвета Алисы для текущего пресета, иначе MT_MODE_NONE
    void listsChanged();            // списки изменены извне (Serial): поправить позицию и value

    // Живой предпросмотр с компьютера: рисует engine(effect) с value, не трогая режим и NVS
    void startPreview(uint8_t effectId, uint16_t value, uint16_t mask = 0, const uint32_t* colors = nullptr);
    void stopPreview();
    bool isPreviewing() const { return previewing; }

private:
    FSMState fsmState;
    bool powered = true;

    InputState* state;
    EffectSequence& effectSequence;
    Effect*& nowEffect;
    CRGB* leds;
    uint16_t numLeds;
    uint8_t* toShowUI;
    PresetStore& presets;

    unsigned long demoLastSwitch = 0;
    uint32_t autoIntervalMs = 33000;   // до следующего автопереключения, 24..42 с

    // Автопереключение: колода индексов плейлиста (каждый по разу за круг) + последние 2 движка
    uint8_t bag[MAX_PRESETS];
    uint8_t bagCount = 0;
    const PresetList* bagList = nullptr;
    uint8_t recentEff[2] = {0xFF, 0xFF};
    uint8_t recentCount = 0;
    int8_t lastIdx = -1;
    uint16_t value = PRESET_DEFAULT_VALUE;
    uint8_t localReport = MT_MODE_NONE;
    uint8_t packMode = MT_MODE_FAV;  // список в FAVORITE: избранное / новый год / хеллоуин

    // MANUAL/DEMO листают main; если Алиса выбрала пресет избранного, которого нет в main,
    // он держится до следующего листания
    bool held = false;
    Preset heldPreset = {EFF_FIREFLY, PRESET_DEFAULT_VALUE};

    bool previewing = false;
    uint8_t previewEffect = 0xFF;
    uint16_t previewValue = PRESET_DEFAULT_VALUE;
    uint16_t previewMask = 0;
    uint32_t previewColors[3] = {0, 0, 0};   // свои цвета Aurora в предпросмотре

    const PresetList& favList() const;
    const PresetList& packList() const;    // список текущего packMode
    const PresetList& colorList() const;   // избранное, а если пусто — main
    void showCurrent();                    // эффект и value текущего элемента плейлиста
    void showPreset(const Preset& p);
    void apply(const Preset& p);
    void enterManualKeeping();             // MANUAL на main, сохраняя текущий вид
    void toggleFavorite();
    void toggleFavMode();                  // 4× клик: режим избранного вкл/выкл
    bool inFavMode() const { return fsmState == FAVORITE && packMode == MT_MODE_FAV; }
    uint32_t rollAutoInterval();                       // 24..42 с с гауссовыми весами
    void restartAutoTimer();                           // отсчёт заново, новый интервал
    void resetAutoDeck(const PresetList& l, int currentIdx);   // новая колода: currentIdx уже сыгран
    uint8_t nextAutoIndex(const PresetList& l);        // следующий из колоды, движок не из последних 2
};
