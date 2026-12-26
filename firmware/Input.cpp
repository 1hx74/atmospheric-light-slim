#include "Input.h"

Input::Input(InputState* outState, int buttonPin)
  : outState(outState),
    buttonPin(buttonPin),
    btnState(IDLE),
    pressStartTime(0),
    lastClickTime(0),
    clickCount(0),
    lastRawButton(HIGH),
    lastDebounceTime(0)
{
}

void Input::begin() {
    pinMode(buttonPin, INPUT_PULLUP);
    state = {};
}

bool Input::readButton() {
    bool currentRaw = digitalRead(buttonPin);
    if (currentRaw != lastRawButton) {
        lastDebounceTime = millis();
    }
    lastRawButton = currentRaw;
    if ((millis() - lastDebounceTime) > DEBOUNCE_MS) {
        return (currentRaw == LOW);
    }
    return (btnState != IDLE && btnState != LONG);
}

void Input::update() {
    state.buttonClick = false;
    state.buttonDoubleClick = false;
    state.buttonTripleClick = false;
    state.buttonFourClick = false;
    state.buttonFiveClick = false;
    state.buttonSixClick = false;
    state.buttonLongPress = false;
    state.buttonPressed = false;

    bool current = readButton();
    unsigned long now = millis();

    switch (btnState) {
        case IDLE:
            if (current) {
                btnState = PRESS;
                pressStartTime = now;
            } else if (clickCount > 0 && (now - lastClickTime) >= DOUBLECLICK_MS) {
                if (clickCount == 1)      state.buttonClick = true;
                else if (clickCount == 2) state.buttonDoubleClick = true;
                else if (clickCount == 3) state.buttonTripleClick = true;
                else if (clickCount == 4) state.buttonFourClick = true;
                else if (clickCount == 5) state.buttonFiveClick = true;
                else if (clickCount == 6) state.buttonSixClick = true;
                // clickCount > 6 намеренно игнорируется
                clickCount = 0;
            }
            break;

        case PRESS:
            if (!current) {
                if ((now - pressStartTime) < LONGPRESS_MS) {
                    clickCount++;
                    lastClickTime = now;
                }
                btnState = IDLE;
            } else if ((now - pressStartTime) >= LONGPRESS_MS) {
                btnState = LONG;
                clickCount = 0;
                state.buttonLongPress = true;
            }
            break;

        case LONG:
            if (!current) {
                btnState = IDLE;
            }
            break;

        default:
            btnState = IDLE;
            break;
    }

    state.buttonPressed = current;
    *outState = state;
}
