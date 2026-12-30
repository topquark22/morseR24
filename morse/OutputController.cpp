#include "OutputController.h"

OutputController outputController;

void OutputController::begin() {
  invalidBlinkTimer_.begin();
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
}

int OutputController::getPWM() {
  return adcToU8(pwmInput_.read());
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
  analogWrite(Configuration::PIN_OUT, value ? getPWM() : 0);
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
  if (invalidBlinkTimer_.is_active() && !invalidBlinkTimer_.read()) {
    digitalWrite(Configuration::PIN_RED, errorIndicator_);
  }
}

// Sets the red LED and other status
void OutputController::setErrorIndicator(bool status) {
  errorIndicator_ = status;
  digitalWrite(Configuration::PIN_RED, status || invalidBlinkTimer_.is_active());
  updateFollower();
}

void OutputController::latchFault(bool blink) {
  if (faultActive_) {
    return;
  }
  cancelInvalidBlink();
  faultActive_ = true;
  faultBlink_ = blink;
  setOutput(false);
  setErrorIndicator(true);
  faultLastChange_ = millis();
}

bool OutputController::serviceFault() {
  if (faultActive_ && faultBlink_) {
    uint32_t now = millis();
    if (now - faultLastChange_ >= 250) {
      setErrorIndicator(!errorIndicator_);
      faultLastChange_ = now;
    }
  }
  return faultActive_;
}
