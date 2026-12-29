#include "ManualControl.h"
#include "morse.h"

ManualControl manualControl;

void ManualControl::begin() {
  pinMode(Configuration::PIN_BUTTON_, INPUT_PULLUP);
}

bool ManualControl::keyPressed() const {
  return !digitalRead(Configuration::PIN_BUTTON_);
}

void ManualControl::setLocalState(bool value) {
  outputController.setOutput(value);
  if (configuration.transmitMode()) {
    transmitInteger(TOKEN_MANUAL, value);
  }
}

void ManualControl::setRemoteState(bool value) {
  outputController.setOutput(value);
}

void ManualControl::runKeyMode() {
  Serial.println(F("Manual mode"));
  int prevValue = -1;
  while (1) {
    int value = keyPressed();
    if (value != prevValue) {
      prevValue = value;
      setLocalState(value);
    }
    delay(10);
    if (Serial.available()) {
      Serial.println(F("Exiting manual mode"));
      return;
    }
  }
}
