#pragma once
#include <Arduino.h>

struct InputState {
  bool buttonPressed;
  bool buttonClick;
  bool buttonDoubleClick;
  bool buttonTripleClick;
  bool buttonFiveClick;
  bool buttonSixClick;
  bool buttonLongPress;
};
