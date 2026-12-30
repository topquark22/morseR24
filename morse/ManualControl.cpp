#include "ManualControl.h"
#include "Configuration.h"
#include "OutputController.h"

ManualControl manualControl;

void ManualControl::begin() {
  key_.begin();
}

bool ManualControl::keyPressed() const {
  return !key_.stable();
}

void ManualControl::setState(bool value) {
  outputController.setOutput(value);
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
