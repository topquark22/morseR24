#include "OutputController.h"

OutputController outputController;

void OutputController::begin() {
  invalidBlinkTimer_.begin();
  communicationErrorTimer_.begin();
  // Establish logical OFF before enabling the output drivers.
  digitalWrite(Configuration::PIN_OUT, LOW);
  digitalWrite(Configuration::PIN_OUT_, HIGH);
  digitalWrite(Configuration::PIN_OUT2, LOW);
  digitalWrite(Configuration::PIN_RED, LOW);

  // Indicator LEDs
  pinMode(Configuration::PIN_RED, OUTPUT); // Red (error condition)
  pinMode(Configuration::PIN_OUT, OUTPUT); // Green (transmitted/received data)
  pinMode(Configuration::PIN_OUT_, OUTPUT); // inverted Green (transmitted/received data)
  pinMode(Configuration::PIN_OUT2, OUTPUT); // output follower (can be enabled/disabled)
}

#ifdef _MORSER24_USE_PWM
void OutputController::initPWM() {
  pwmInput_.begin();
  pwmDuty_ = adcToU8(pwmInput_.read());
  pwmSampleTimer_.start();
}

int OutputController::getPWM() const {
  return pwmDuty_;
}

void OutputController::servicePWM() {
  if (faultActive_ || !pwmSampleTimer_.expired()) {
    return;
  }
  // Sample once after a stall, rather than catching up missed periods.
  pwmSampleTimer_.reset();
  const uint8_t duty = adcToU8(pwmInput_.read());
  if (duty != pwmDuty_) {
    pwmDuty_ = duty;
    if (logicalSignal_) {
      analogWrite(Configuration::PIN_OUT, pwmDuty_);
    }
  }
}
#endif

void OutputController::setOutput(bool value) {
  if (faultActive_) {
    value = false;
  }
  logicalSignal_ = value;
  if (value) {
    digitalWrite(Configuration::PIN_OUT_, LOW);
  }
#ifdef _MORSER24_USE_PWM
  analogWrite(Configuration::PIN_OUT, value ? pwmDuty_ : 0);
#else
  digitalWrite(Configuration::PIN_OUT, value);
#endif
  if (!value) {
    digitalWrite(Configuration::PIN_OUT_, HIGH);
  }
  updateFollower();
}

void OutputController::updateFollower() {
  digitalWrite(Configuration::PIN_OUT2, errorIndicator_ || (logicalSignal_ && followerEnabled_));
}

void OutputController::setFollower(bool enabled) {
  followerEnabled_ = enabled;
  updateFollower();
}

void OutputController::blinkRadioStartup(bool transmitMode) {
  // visual indication that radio has started:
  // single blink for transmitter (master), double blink for receiver (slave)
  blinkRedLED(100);
  if (!transmitMode) {
    delay(100);
    blinkRedLED(100);
  }
}

void OutputController::blinkRedLED(unsigned long ms) {
  digitalWrite(Configuration::PIN_RED, HIGH);
  delay(ms);
  digitalWrite(Configuration::PIN_RED, errorIndicator_);
}

void OutputController::startInvalidBlink(uint32_t ms) {
  if (faultActive_ || errorIndicator_) {
    return;
  }
  invalidBlinkTimer_.reset();
  digitalWrite(Configuration::PIN_RED, HIGH);
  invalidBlinkTimer_.set_pulse_ms(ms);
  invalidBlinkTimer_.trigger();
}

void OutputController::cancelInvalidBlink() {
  if (invalidBlinkTimer_.is_active()) {
    invalidBlinkTimer_.reset();
    digitalWrite(Configuration::PIN_RED, errorIndicator_);
  }
}

void OutputController::serviceStatus() {
  if (faultActive_) {
    return;
  }
  if (communicationErrorTimer_.is_active() && !communicationErrorTimer_.read()) {
    setErrorIndicator(false);
  }
  if (invalidBlinkTimer_.is_active() && !invalidBlinkTimer_.read()) {
    digitalWrite(Configuration::PIN_RED, errorIndicator_);
  }
}

void OutputController::setErrorIndicator(bool status) {
  if (faultActive_) {
    return;
  }
  if (status) {
    // Coalesce errors during the active pulse without extending it.
    if (communicationErrorTimer_.read()) {
      return;
    }
    communicationErrorTimer_.trigger();
    invalidBlinkTimer_.reset();
  } else {
    communicationErrorTimer_.reset();
  }
  applyErrorIndicator(status);
}

// Apply the communication-error or persistent-fault indicator level.
void OutputController::applyErrorIndicator(bool status) {
  errorIndicator_ = status;
  digitalWrite(Configuration::PIN_RED, status || invalidBlinkTimer_.is_active());
  updateFollower();
}

void OutputController::latchFault(bool blink) {
  if (faultActive_) {
    return;
  }
  cancelInvalidBlink();
  communicationErrorTimer_.reset();
  faultActive_ = true;
  faultBlink_ = blink;
  setOutput(false);
  applyErrorIndicator(true);
  faultLastChange_ = millis();
}

bool OutputController::serviceFault() {
  if (faultActive_ && faultBlink_) {
    uint32_t now = millis();
    if (now - faultLastChange_ >= 250) {
      applyErrorIndicator(!errorIndicator_);
      faultLastChange_ = now;
    }
  }
  return faultActive_;
}
