#include "FSM.h"
#include "UI.h"
#include <esp_random.h>

FSM::FSM(InputState* state, EffectSequence& effectSequence, Effect*& nowEffect,
         CRGB* leds, uint16_t NUM_LEDS, uint8_t* toShowUI, PresetStore& presets)
    : fsmState(LOAD),
      state(state),
      effectSequence(effectSequence),
      nowEffect(nowEffect),
      leds(leds),
      numLeds(NUM_LEDS),
      toShowUI(toShowUI),
      presets(presets)
{}

FSMState FSM::getState() const {
    return fsmState;
}

void FSM::setState(FSMState newState) {
    fsmState = newState;
}

bool FSM::isOn() const {
    return powered;
}

const PresetList& FSM::favList() const { return presets.list(PL_FAV); }

const PresetList& FSM::packList() const {
    return presets.list(packMode == MT_MODE_NY ? PL_NY : packMode == MT_MODE_HW ? PL_HW : PL_FAV);
}

const PresetList& FSM::colorList() const {
    return favList();   // цвета Алисы — только избранное; пустое избранное — слоты ничего не делают
}

static void applyAuroraColors(Effect* e, const Preset& p) {
    CRGB c[3];
    for (int k = 0; k < 3; k++) c[k] = CRGB((p.colors[k] >> 16) & 0xFF, (p.colors[k] >> 8) & 0xFF, p.colors[k] & 0xFF);
    e->setAuroraColors(c, presetAuroraCustom(p));
    e->setSingleColor(c[0], presetGarlandCustom(p));
}

void FSM::apply(const Preset& p) {
    Effect* e = effectSequence.engine(p.effect);
    e->setPaletteMask(p.mask);   // до begin(): первый цикл уже с нужной палитрой
    applyAuroraColors(e, p);
    if (e != nowEffect) {
        nowEffect = e;
        nowEffect->begin(leds, numLeds);
    }
    value = constrain(p.value, 0, 1023);
}

void FSM::showCurrent() {
    held = false;
    apply(effectSequence.currentPreset());
}

void FSM::showPreset(const Preset& p) {
    heldPreset = p;
    held = true;
    apply(p);
}

Preset FSM::currentPreset() const {
    if (previewing) {
        Preset p{previewEffect, previewValue, previewMask};
        for (int k = 0; k < 3; k++) p.colors[k] = previewColors[k];
        return p;
    }
    return held ? heldPreset : effectSequence.currentPreset();
}

void FSM::setNumLeds(uint16_t n) {
    numLeds = n;
    if (nowEffect) nowEffect->begin(leds, numLeds);
}

void FSM::setPower(bool on) {
    if (on == powered) return;
    powered = on;
    if (!on) return;
    restartAutoTimer();                     // авторежим не должен сразу переключиться
    if (nowEffect) nowEffect->begin(leds, numLeds);   // чистый старт, value и режим те же
}

// режим от хаба: избранное / демо / подборка / слот цвета; без служебных анимаций (они только у кнопки)
void FSM::selectMode(uint8_t mode) {
    if (fsmState == LOAD) return;
    if (mode >= MT_MODE_COLOR0) {
        const PresetList& src = colorList();
        if (!src.count) return;
        Preset p = src.items[(mode - MT_MODE_COLOR0) % src.count];   // слотов больше, чем пресетов — по кругу
        if (fsmState == MANUAL && presetSame(currentPreset(), p)) return;
        enterManualKeeping();
        // позиция в main — тот же пресет, иначе тот же эффект, иначе как есть
        const PresetList& main = presets.list(PL_MAIN);
        int at = -1, sameEff = -1;
        for (int i = 0; i < main.count; i++) {
            if (presetSame(main.items[i], p)) { at = i; break; }
            if (sameEff < 0 && main.items[i].effect == p.effect) sameEff = i;
        }
        effectSequence.select(at >= 0 ? at : sameEff >= 0 ? sameEff : effectSequence.index());
        if (at >= 0) showCurrent();
        else showPreset(p);
        setState(MANUAL);
    } else if (mode == MT_MODE_DEMO) {
        if (fsmState == DEMO) return;
        if (effectSequence.currentList() != &presets.list(PL_MAIN) || held) enterManualKeeping();
        restartAutoTimer();
        resetAutoDeck(presets.list(PL_MAIN), effectSequence.index());
        setState(DEMO);
    } else if (mode == MT_MODE_FAV || mode == MT_MODE_NY || mode == MT_MODE_HW) {
        const PresetList& l = presets.list(mode == MT_MODE_NY ? PL_NY : mode == MT_MODE_HW ? PL_HW : PL_FAV);
        if (fsmState == FAVORITE && packMode == mode) return;   // уже в этой подборке / избранном
        if (!l.count) return;   // пустой список — ничего не меняем
        packMode = mode;
        effectSequence.setList(&l, 0);
        showCurrent();          // с первого элемента, со своим value
        restartAutoTimer();
        resetAutoDeck(l, 0);
        setState(FAVORITE);
    }
}

// перейти в MANUAL: плейлист main, текущий вид сохраняется
void FSM::enterManualKeeping() {
    Preset p = currentPreset();
    const PresetList& main = presets.list(PL_MAIN);
    if (effectSequence.currentList() == &main && !held) return;
    int at = -1, sameEff = -1;
    for (int i = 0; i < main.count; i++) {
        if (presetSame(main.items[i], p)) { at = i; break; }
        if (sameEff < 0 && main.items[i].effect == p.effect) sameEff = i;
    }
    effectSequence.setList(&main, at >= 0 ? at : sameEff >= 0 ? sameEff : 0);
    if (at >= 0) showCurrent();
    else showPreset(p);
}

void FSM::update() {
    if (!state) return;

    if (previewing) {
        effectSequence.engine(previewEffect)->update(previewValue);
        return;
    }
    if (!powered) return;

    if (state->buttonLongPress && fsmState != LOAD) toggleFavorite();   // избранное одинаково во всех режимах
    if (state->buttonFourClick && fsmState != LOAD) toggleFavMode();    // 4× клик: режим избранного

    switch (fsmState) {
        case LOAD:
            effectSequence.setList(&presets.list(PL_MAIN), 0);
            showCurrent();
            toShowUI[static_cast<int>(UIAnimation::LOAD_EFFECT)] += 1;

            if (favList().count) {
                packMode = MT_MODE_FAV;
                effectSequence.setList(&favList(), 0);
                showCurrent();
                restartAutoTimer();
                resetAutoDeck(favList(), 0);
                setState(FAVORITE);
            } else {
                setState(MANUAL);
            }
            break;

        case MANUAL:
            if (state->buttonDoubleClick || state->buttonTripleClick) {
                bool wasHeld = held;
                held = false;
                if (!wasHeld) {
                    if (state->buttonDoubleClick) effectSequence.next();
                    else effectSequence.prev();
                }
                showCurrent();   // после пресета Алисы вне main — сначала сам элемент main
                localReport = MT_MODE_MANUAL;
            }
            nowEffect->update(value);
            break;

        case DEMO: {
            unsigned long now = millis();
            if (state->buttonDoubleClick || state->buttonTripleClick) {
                setState(MANUAL);
                toShowUI[static_cast<int>(UIAnimation::MANUAL_EFFECT)] += 1;
                localReport = MT_MODE_MANUAL;
                break;
            }
            if (now - demoLastSwitch >= autoIntervalMs) {
                restartAutoTimer();
                effectSequence.select(nextAutoIndex(presets.list(PL_MAIN)));
                showCurrent();   // held сбрасывается; автоцикл демо хабу не сообщаем: зона CT та же
            }
            nowEffect->update(value);
            break;
        }

        case FAVORITE: {
            unsigned long now = millis();

            if (state->buttonDoubleClick || state->buttonTripleClick) {
                enterManualKeeping();
                setState(MANUAL);
                toShowUI[static_cast<int>(UIAnimation::MANUAL_EFFECT)] += 1;
                localReport = MT_MODE_MANUAL;
                break;
            }

            if (now - demoLastSwitch >= autoIntervalMs) {
                restartAutoTimer();
                const PresetList& l = packList();
                if (!l.count) {
                    enterManualKeeping();
                    effectSequence.next();
                    showCurrent();
                } else {
                    if (effectSequence.currentList() != &l) effectSequence.setList(&l, 0);
                    effectSequence.select(nextAutoIndex(l));
                    showCurrent();
                }
            }

            nowEffect->update(value);
            break;
        }
    }
}

// 4× клик: вне режима избранного — войти в него (с первого элемента, DemoAnim),
// в режиме избранного — назад в MANUAL на main с сохранением текущего вида (ManualAnim).
// Пустое избранное — ничего не меняем, как при выборе избранного из Алисы.
void FSM::toggleFavMode() {
    if (inFavMode()) {
        enterManualKeeping();
        setState(MANUAL);
        toShowUI[static_cast<int>(UIAnimation::MANUAL_EFFECT)] += 1;
        localReport = MT_MODE_MANUAL;
        return;
    }
    const PresetList& l = favList();
    if (!l.count) return;
    packMode = MT_MODE_FAV;
    effectSequence.setList(&l, 0);
    showCurrent();
    restartAutoTimer();
    resetAutoDeck(l, 0);
    setState(FAVORITE);
    toShowUI[static_cast<int>(UIAnimation::DEMO_EFFECT)] += 1;
    localReport = MT_MODE_FAV;
}

void FSM::toggleFavorite() {
    Preset p = currentPreset();

    if (presets.favIndexOf(p) >= 0) {
        bool viewing = fsmState == FAVORITE && packMode == MT_MODE_FAV;
        int at = effectSequence.index();
        int removed = presets.favIndexOf(p);
        presets.removeFav(p);
        toShowUI[static_cast<int>(UIAnimation::FAV_REMOVE_EFFECT)] += 1;
        if (viewing) {
            if (!favList().count) {
                enterManualKeeping();
                setState(MANUAL);
            } else {
                effectSequence.select(removed < at ? at - 1 : at);
                showCurrent();
                resetAutoDeck(favList(), effectSequence.index());   // индексы сдвинулись
            }
        }
    } else if (presets.addFav(p)) {
        toShowUI[static_cast<int>(UIAnimation::FAV_ADD_EFFECT)] += 1;
    }
}

uint8_t FSM::takeLocalReport() {
    uint8_t m = localReport;
    localReport = MT_MODE_NONE;
    return m;
}

uint8_t FSM::mode() const {
    switch (fsmState) {
        case MANUAL:   return MT_MODE_MANUAL;
        case DEMO:     return MT_MODE_DEMO;
        case FAVORITE: return packMode;
        default:       return MT_MODE_NONE;
    }
}

uint8_t FSM::colorSlot() const {
    const PresetList& src = colorList();
    Preset p = held ? heldPreset : effectSequence.currentPreset();
    for (int i = 0; i < src.count; i++)
        if (presetSame(src.items[i], p)) return MT_MODE_COLOR0 + i;
    // тот же эффект с другим value — первый подходящий
    for (int i = 0; i < src.count; i++)
        if (src.items[i].effect == p.effect) return MT_MODE_COLOR0 + i;
    return MT_MODE_NONE;
}

void FSM::restore(uint8_t m, int idx, bool idxIsEffect) {
    if (fsmState != LOAD || idx < 0) return;
    const PresetList& main = presets.list(PL_MAIN);
    auto findEffect = [](const PresetList& l, int eff) {
        for (int i = 0; i < l.count; i++) if (l.items[i].effect == eff) return i;
        return 0;
    };
    int at = idxIsEffect ? findEffect(main, idx) : idx;
    effectSequence.setList(&main, at);
    showCurrent();
    restartAutoTimer();
    if (m == MT_MODE_DEMO) {
        resetAutoDeck(main, effectSequence.index());
        setState(DEMO);
    } else setState(MANUAL);

    if (m == MT_MODE_FAV || m == MT_MODE_NY || m == MT_MODE_HW) {
        const PresetList& l = presets.list(m == MT_MODE_NY ? PL_NY : m == MT_MODE_HW ? PL_HW : PL_FAV);
        if (!l.count) return;
        packMode = m;
        effectSequence.setList(&l, idxIsEffect ? findEffect(l, idx) : idx);
        showCurrent();
        resetAutoDeck(l, effectSequence.index());
        setState(FAVORITE);
    }
    if (powered) toShowUI[static_cast<int>(UIAnimation::LOAD_EFFECT)] += 1;
}

void FSM::listsChanged() {
    if (fsmState == LOAD || previewing) return;   // после предпросмотра stopPreview() сам покажет текущий пресет
    if (fsmState == FAVORITE) {
        const PresetList& l = packList();
        if (!l.count) {
            enterManualKeeping();
            setState(MANUAL);
        } else {
            effectSequence.setList(&l, effectSequence.index());
            showCurrent();
            resetAutoDeck(l, effectSequence.index());
        }
        return;
    }
    const PresetList& main = presets.list(PL_MAIN);
    effectSequence.setList(&main, effectSequence.currentList() == &main ? effectSequence.index() : 0);
    if (held) apply(heldPreset);
    else showCurrent();
    if (fsmState == DEMO) resetAutoDeck(main, effectSequence.index());
}

void FSM::startPreview(uint8_t effectId, uint16_t v, uint16_t mask, const uint32_t* colors) {
    if (effectId >= EFF_COUNT) return;
    Effect* e = effectSequence.engine(effectId);
    Preset p{effectId, (uint16_t)constrain(v, 0, 1023), mask};
    if (colors) for (int k = 0; k < 3; k++) p.colors[k] = colors[k];
    // перезапуск только при смене эффекта или палитры; движение ползунка value — плавно
    if (!previewing || previewEffect != effectId || previewMask != mask || nowEffect != e) {
        e->setPaletteMask(mask);
        applyAuroraColors(e, p);
        e->begin(leds, numLeds);
        nowEffect = e;
    }
    previewing = true;
    previewEffect = effectId;
    previewValue = constrain(v, 0, 1023);
    previewMask = mask;
    for (int k = 0; k < 3; k++) previewColors[k] = p.colors[k];
    applyAuroraColors(e, p);   // смена своих цветов Aurora — сразу, без перезапуска
}

void FSM::stopPreview() {
    if (!previewing) return;
    previewing = false;
    previewEffect = 0xFF;
    nowEffect = nullptr;
    if (fsmState == LOAD) return;
    effectSequence.select(effectSequence.index());   // список мог стать короче
    Preset p = held ? heldPreset : effectSequence.currentPreset();
    apply(p);   // nowEffect == nullptr — эффект стартует заново
    // списки могли поменяться во время предпросмотра (listsChanged() его пропускает)
    if (fsmState == DEMO) resetAutoDeck(presets.list(PL_MAIN), effectSequence.index());
    else if (fsmState == FAVORITE) resetAutoDeck(packList(), effectSequence.index());
}

// ---------------------------------------------------------------------------
// Автопереключение в DEMO и FAVORITE (избранное / новый год / хеллоуин):
// интервал 24..42 с с гауссовыми весами, эффекты — из колоды (каждый пресет плейлиста
// по разу за круг), по возможности не тот же движок, что в последних 2 показах.
// ---------------------------------------------------------------------------

// {24, 27, 30, 33, 36, 39, 42} с, веса {1, 3, 5, 6, 5, 3, 1}, сумма 24
uint32_t FSM::rollAutoInterval() {
    static const uint8_t weights[7] = {1, 3, 5, 6, 5, 3, 1};
    uint8_t r = esp_random() % 24;
    uint8_t i = 0;
    while (i < 6 && r >= weights[i]) r -= weights[i++];
    return (24 + 3 * i) * 1000UL;
}

void FSM::restartAutoTimer() {
    demoLastSwitch = millis();
    autoIntervalMs = rollAutoInterval();
}

void FSM::resetAutoDeck(const PresetList& l, int currentIdx) {
    bagList = &l;
    bagCount = 0;
    recentCount = 0;
    lastIdx = -1;
    bool played = currentIdx >= 0 && currentIdx < l.count;
    uint8_t shown = played ? l.items[currentIdx].effect : 0xFF;
    if (held) {   // показан пресет Алисы вне main: в колоде он не сыгран, но его движок — последний
        shown = heldPreset.effect;
        if (!played || l.items[currentIdx].effect != shown) played = false;
    }
    if (played) lastIdx = currentIdx;
    if (shown != 0xFF) recentEff[recentCount++] = shown;
    for (uint8_t i = 0; i < l.count; i++)
        if (!played || i != currentIdx) bag[bagCount++] = i;
}

uint8_t FSM::nextAutoIndex(const PresetList& l) {
    if (l.count <= 1) return 0;
    if (bagList != &l) resetAutoDeck(l, effectSequence.index());
    if (!bagCount)   // круг сыгран — новая колода из всех
        for (uint8_t i = 0; i < l.count; i++) bag[bagCount++] = i;

    // ступени: 1 — движок не из последних 2; 2 — не как у последнего; 3 — не тот же пресет; 4 — любой
    uint8_t pos = 0;
    for (uint8_t tier = 1; tier <= 4; tier++) {
        uint8_t ok[MAX_PRESETS], n = 0;
        for (uint8_t i = 0; i < bagCount; i++) {
            uint8_t idx = bag[i], eff = l.items[idx].effect;
            if (tier < 4 && idx == lastIdx) continue;
            if (tier == 1 && ((recentCount > 0 && eff == recentEff[0]) || (recentCount > 1 && eff == recentEff[1]))) continue;
            if (tier == 2 && recentCount > 0 && eff == recentEff[recentCount - 1]) continue;
            ok[n++] = i;
        }
        if (n) { pos = ok[esp_random() % n]; break; }
    }

    uint8_t chosen = bag[pos];
    bag[pos] = bag[--bagCount];
    if (recentCount < 2) recentEff[recentCount++] = l.items[chosen].effect;
    else { recentEff[0] = recentEff[1]; recentEff[1] = l.items[chosen].effect; }
    lastIdx = chosen;
    return chosen;
}
