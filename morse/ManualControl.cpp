#include "ManualControl.h"
#include "Application.h"
#include "Configuration.h"
#include "OutputController.h"
#include "SerialConsole.h"
#include <GPIOUtils.h>

ManualControl manualControl;

void ManualControl::begin() {
  pinMode(Configuration::PIN_BUTTON_, INPUT_PULLUP);
}

bool ManualControl::keyPressed() const {
  return !digitalRead(Configuration::PIN_BUTTON_);
}

void ManualControl::setState(bool value) {
  outputController.setOutput(value);
}

void ManualControl::runKeyMode() {
  serialConsole.println(F("Manual mode"));
  Debounce key(Configuration::PIN_BUTTON_, INPUT_PULLUP, 5);
  key.begin();
  int prevValue = -1;
  while (1) {
    int value = !key.read();
    if (value != prevValue) {
      prevValue = value;
      application.setManualKeyState(value);
    }
    if (application.manualKeyInterrupted()) {
      serialConsole.println(F("Exiting manual mode"));
      return;
    }
  }
}
