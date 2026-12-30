#include "ManualControl.h"
#include "Configuration.h"
#include "OutputController.h"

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

bool ManualControl::beginKeyMode() {
  key_.begin();
  return !key_.stable();
}

void ManualControl::sampleKey() {
  key_.read();
}

bool ManualControl::keyDepressed() const {
  return key_.fell();
}

bool ManualControl::keyReleased() const {
  return key_.rose();
}
