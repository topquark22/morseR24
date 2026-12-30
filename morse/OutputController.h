#pragma once

#include <Arduino.h>
#include "Configuration.h"

#include <GPIOUtils.h>

class OutputController {
public:
  // Establish logical OFF before enabling the output drivers.
  void begin();

#ifdef _MORSER24_USE_PWM
  void initPWM();
  int getPWM() const;
  void servicePWM();
#endif

  bool logicalSignal() const { return logicalSignal_; }
  void setOutput(bool value);

  // Apply the current configured follower without changing D5 or D3.
  // The committed setting belongs to MessageStore.
  void setFollower(bool enabled);

  void blinkRadioStartup(bool transmitMode);
  void blinkRedLED(unsigned long ms);
  void startInvalidBlink(uint32_t ms);
  void cancelInvalidBlink();
  void serviceStatus();
  // Start a finite communication-error indication, or explicitly clear it.
  void setErrorIndicator(bool status);

  // Retain the existing latched fault and its solid/blinking indication.
  bool faultActive() const { return faultActive_; }
  void latchFault(bool blink);
  bool serviceFault();

private:
  void updateFollower();
  void applyErrorIndicator(bool status);

  bool logicalSignal_ = false;
  bool followerEnabled_ = Configuration::DEFAULT_FOLLOWER;
  bool errorIndicator_ = false;
  OneShotEvent invalidBlinkTimer_{0, false};
  OneShotEvent communicationErrorTimer_{1000, false};

  bool faultActive_ = false;
  bool faultBlink_ = false;
  uint32_t faultLastChange_ = 0;

#ifdef _MORSER24_USE_PWM
  Dejitter pwmInput_{Configuration::PIN_PWM, 2, 2};
  PeriodicTimer pwmSampleTimer_{10, false};
  uint8_t pwmDuty_ = 0;
#endif
};

extern OutputController outputController;
