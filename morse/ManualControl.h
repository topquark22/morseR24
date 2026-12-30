#pragma once

#include "Configuration.h"
#include <GPIOUtils.h>

class ManualControl {
public:
  void begin();
  bool keyPressed() const;

  // Apply the accepted manual state. Application decides whether to transmit it.
  void setState(bool value);

  bool beginKeyMode();
  void sampleKey();
  bool buttonDepressed() const;
  bool buttonReleased() const;

private:
  Debounce key_{Configuration::PIN_BUTTON_, INPUT_PULLUP, 5};
};

extern ManualControl manualControl;
