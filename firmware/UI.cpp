#include <Arduino.h>
#include <FastLED.h>
#include "UI.h"

#include "LoadAnim.h"
#include "DemoAnim.h"
#include "ManualAnim.h"
#include "FavAddAnim.h"
#include "FavRemoveAnim.h"

UI::UI(CRGB* leds, uint16_t numLeds, uint8_t* toShowUI) :
       toShowUI(toShowUI),
       leds(leds),
       numLeds(numLeds)
{
    anim[0] = new LoadAnim();
    anim[1] = new DemoAnim();
    anim[2] = new ManualAnim();
    anim[3] = new FavAddAnim();
    anim[4] = new FavRemoveAnim();
}

void UI::setNumLeds(uint16_t n) {
    numLeds = n;
}

void UI::reset() {
    bPlay = false;
    for (short i = 0; i < ANIM_COUNT; i++) toShowUI[i] = 0;
}

void UI::update() {

    if (bPlay && nowEffect) {
        nowEffect->update(0);
        if (millis() - startShow > endShow) {
            toShowUI[idx] -= 1;
            bPlay = false;
        }
        return;
    }

    for (short i = 0; i < ANIM_COUNT; i++) {
        if (toShowUI[i] == 0) { continue; }

        if (!bPlay) {
            bPlay = true;
            idx = i;
            startShow = millis();
            nowEffect = anim[idx];
            endShow = nowEffect->getTime();
            nowEffect->begin(leds, numLeds);
            break;
        }
    }
}