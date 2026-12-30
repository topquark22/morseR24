/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "Application.h"
#include "Configuration.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "ManualControl.h"
#include "PlaybackEngine.h"
#include "SerialConsole.h"
#include "RadioTransport.h"

Application application;

void Application::begin() {

  serialConsole.begin();

  manualControl.begin();

  outputController.begin();
  playbackEngine.begin();

  const __FlashStringHelper* configError = configuration.begin();
  if (configError != nullptr) {
    enterFault(configError, false);
    return;
  }
  
#ifdef _MORSER24_USE_PWM
  outputController.initPWM();

  int pwm = outputController.getPWM();
  if (pwm < 255) {
    serialConsole.print(F("Warning: PWM = ")); serialConsole.println(pwm);
  }
#endif

  bool initializedBank;
  const __FlashStringHelper* storeError = messageStore.begin(initializedBank);
  if (initializedBank) {
    serialConsole.print(F("Initializing unused message bank "));
    serialConsole.println(configuration.msgBankId());
    serialConsole.print(F("-- speed set to "));
    serialConsole.println(Configuration::DEFAULT_DOT_MS);
    serialConsole.print(F("-- pause set to "));
    serialConsole.println(Configuration::DEFAULT_PAUSE_MS);
  }
  
  serialConsole.print(F("Message bank #"));
  serialConsole.println(configuration.msgBankId());

  if (storeError != nullptr) {
    enterFault(storeError);
    return;
  }

  outputController.setFollower(messageStore.followerEnabled());

  if (configuration.radioEnabled()) {
    const __FlashStringHelper* radioError = radioTransport.begin();
    if (radioError != nullptr) {
      enterFault(radioError);
      return;
    }
    outputController.blinkRadioStartup(configuration.transmitMode());
  } else {
    serialConsole.println(F("Radio disabled"));
  }

  serialConsole.showSettings();
  if (configuration.transmitMode()) {
    if (configuration.radioEnabled()) {
      serialConsole.println(F("Configured as master\n"));
    } else {
      serialConsole.println(F("Configured as standalone\n"));
    }
    serialConsole.showInstructions();
  } else {
    serialConsole.println(F("Configured as slave\n"));
  }
}

void Application::service() {
  if (outputController.serviceFault()) {
    return;
  }
  outputController.serviceStatus();
#ifdef _MORSER24_USE_PWM
  outputController.servicePWM();
#endif
  if (serviceLocalKey()) {
    return;
  }
  if (configuration.transmitMode()) {
    serviceTransmitter();
  } else {
    serviceReceiver();
  }
}

void Application::enterFault(const __FlashStringHelper* cause, bool blink) {
  if (outputController.faultActive()) {
    return;
  }
  syncAfterPause_ = false;
  playbackEngine.setEnabled(false);
  outputController.latchFault(blink);
  serialConsole.print(F("FAULT: "));
  serialConsole.println(cause);
}

/*
   Sets the duration of 1 dot in ms
*/
bool Application::setSpeed(uint32_t t_dot_ms, Source source) {
  if (!MessageStore::isValidTimingChange(t_dot_ms, messageStore.pauseDuration())) {
    serialConsole.println(F("Invalid speed"));
    return false;
  }
  const bool restart = playbackEngine.enabled() && !localKeyActive_;
  if (restart) {
    playbackEngine.cancelCycle();
  }
  messageStore.setSpeed(t_dot_ms);
  serialConsole.print(F("-- speed set to "));
  serialConsole.println(messageStore.dotDuration());
  if (source == Source::SERIAL_INPUT) {
    radioTransport.transmitInteger(RadioTransport::TOKEN_SPEED, messageStore.dotDuration());
  }
  if (restart) {
    playbackEngine.restartAfterPause();
  }
  return true;
}

bool Application::setPause(uint32_t t_pause_ms, Source source) {
  if (!MessageStore::isValidTimingChange(messageStore.dotDuration(), t_pause_ms)) {
    serialConsole.println(F("Invalid pause"));
    return false;
  }
  const bool restart = playbackEngine.enabled() && !localKeyActive_;
  if (restart) {
    playbackEngine.cancelCycle();
  }
  messageStore.setPause(t_pause_ms);
  serialConsole.print(F("-- pause set to "));
  serialConsole.println(messageStore.pauseDuration());
  if (source == Source::SERIAL_INPUT) {
    radioTransport.transmitInteger(RadioTransport::TOKEN_PAUSE, messageStore.pauseDuration());
  }
  if (restart) {
    playbackEngine.restartAfterPause();
  }
  return true;
}

bool Application::setFollow(uint32_t follow, Source source) {
  if (follow > 1) {
    return false;
  }
  if (source == Source::SERIAL_INPUT) {
    serialConsole.println();
    serialConsole.print(F("-- "));
    serialConsole.print(follow ? "Enabling" : "Disabling");
    serialConsole.println(F(" secondary output"));
  }
  // Apply the accepted output change before the synchronous EEPROM write.
  outputController.setFollower(follow != 0);
  if (!messageStore.setFollow(follow)) {
    return false;
  }
  if (source == Source::SERIAL_INPUT) {
    radioTransport.transmitInteger(RadioTransport::TOKEN_FOLLOWER, follow);
  }
  return true;
}

void Application::publishMessage() {
  syncAfterPause_ = false;
  playbackEngine.setEnabled(true);
  radioTransport.transmitMessage();
}

void Application::resumeMessage() {
  playbackEngine.setEnabled(false);
  outputController.setOutput(false);
  serialConsole.println(F("-- Resuming message output"));
  playbackEngine.restartAfterPause();
  syncAfterPause_ = messageStore.messageLength() > 0;
  if (!syncAfterPause_) {
    radioTransport.transmitMessage();
  }
}

void Application::clearMessage() {
  playbackEngine.setEnabled(false);
  outputController.setOutput(false);
  serialConsole.println(F("-- Message cleared"));
  messageStore.clearMessage();
  publishMessage();
}

void Application::beginMessageEdit() {
  syncAfterPause_ = false;
  playbackEngine.setEnabled(false);
  outputController.setOutput(false);
  serialConsole.println(F("-- Data received on serial monitor\n"));
}

void Application::finishMessageEdit() {
  publishMessage();
  skipPlaybackOnce_ = true;
}

void Application::setManualOutput(bool value) {
  syncAfterPause_ = false;
  playbackEngine.setEnabled(false);
  serialConsole.print(F("-- Turning output "));
  serialConsole.println(value ? "on" : "off");
  setManualKeyState(value);
}

void Application::setManualKeyState(bool value) {
  manualControl.setState(value);
  if (configuration.transmitMode()) {
    radioTransport.transmitInteger(RadioTransport::TOKEN_MANUAL, value);
  }
}

bool Application::serviceLocalKey() {
  if (!localKeyActive_) {
    if (!manualControl.keyPressed()) {
      return false;
    }
    playbackEngine.cancelCycle();
    syncAfterPause_ = false;
    localKeyActive_ = true;
    serialConsole.println(F("Manual mode"));
    setManualKeyState(manualControl.beginKeyMode());
    return true;
  }

  manualControl.sampleKey();
  if (manualControl.keyDepressed()) {
    setManualKeyState(true);
  } else if (manualControl.keyReleased()) {
    setManualKeyState(false);
  }
  // Preserve the legacy exit on pending serial input until mode-policy integration.
  if (serialConsole.available()) {
    serialConsole.println(F("Exiting manual mode"));
    localKeyActive_ = false;
  }
  return localKeyActive_;
}

void Application::serviceTransmitter() {
  const bool processed = serialConsole.available() && serialConsole.processInput();
  if (skipPlaybackOnce_) {
    if (!processed) {
      skipPlaybackOnce_ = false;
    }
    return;
  }
  // A complete command is not an idle iteration, but must not prevent an
  // already armed playback phase from expiring.
  if (processed && playbackEngine.state() == PlaybackEngine::State::IDLE) {
    return;
  }
  if (playbackEngine.service() && syncAfterPause_) {
    syncAfterPause_ = false;
    radioTransport.transmitMessage();
  }
}

void Application::serviceReceiver() {
  if (radioTransport.available()) {
    dispatchRadioPacket();
  }
  playbackEngine.service();
}

void Application::dispatchRadioPacket() {
  switch (radioTransport.takePacket()) {
    case RadioTransport::TOKEN_MESSAGE: {
      playbackEngine.setEnabled(false);
      outputController.setOutput(false);
      if (radioTransport.receiveMessage()) {
        playbackEngine.setEnabled(true);
      } else {
        outputController.setErrorIndicator(true);
      }
      break;
    }
    case RadioTransport::TOKEN_MANUAL: { // special case manual transmission
      uint32_t value = radioTransport.decodeInteger();
      if (value > 1) {
        serialConsole.println(F("Invalid manual packet value"));
        outputController.setErrorIndicator(true);
        break;
      }
      playbackEngine.setEnabled(false);
      manualControl.setState(value);
      break;
    }
    case RadioTransport::TOKEN_SPEED: { // speed was transmitted
      if (!setSpeed(radioTransport.decodeInteger(), Source::RADIO_PACKET)) {
        outputController.setErrorIndicator(true);
      }
      break;
    }
    case RadioTransport::TOKEN_PAUSE: { // pause was transmitted
      if (!setPause(radioTransport.decodeInteger(), Source::RADIO_PACKET)) {
        outputController.setErrorIndicator(true);
      }
      break;
    }
    case RadioTransport::TOKEN_FOLLOWER: { // follower control command received
      if (!setFollow(radioTransport.decodeInteger(), Source::RADIO_PACKET)) {
        serialConsole.println();
        serialConsole.println(F("Invalid follower packet value"));
        outputController.setErrorIndicator(true);
      }
      break;
    }
    default: { // invalid packet token
      serialConsole.println(F("Invalid packet received"));
      outputController.setErrorIndicator(true);
    }
  }
}
