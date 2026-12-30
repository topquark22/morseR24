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
  playbackEngine.setEnabled(false);
  outputController.latchFault(blink);
  serialConsole.print(F("FAULT: "));
  serialConsole.println(cause);
}

/*
   Sets the duration of 1 dot in ms
*/
bool Application::setSpeed(uint32_t t_dot_ms, Source source) {
  if (!messageStore.setSpeed(t_dot_ms)) {
    serialConsole.println(F("Invalid speed"));
    return false;
  }
  serialConsole.print(F("-- speed set to "));
  serialConsole.println(messageStore.dotDuration());
  if (source == Source::SERIAL_INPUT) {
    radioTransport.transmitInteger(RadioTransport::TOKEN_SPEED, messageStore.dotDuration());
  }
  return true;
}

bool Application::setPause(uint32_t t_pause_ms, Source source) {
  if (!messageStore.setPause(t_pause_ms)) {
    serialConsole.println(F("Invalid pause"));
    return false;
  }
  serialConsole.print(F("-- pause set to "));
  serialConsole.println(messageStore.pauseDuration());
  if (source == Source::SERIAL_INPUT) {
    radioTransport.transmitInteger(RadioTransport::TOKEN_PAUSE, messageStore.pauseDuration());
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
  playbackEngine.setEnabled(true);
  radioTransport.transmitMessage();
}

void Application::resumeMessage() {
  serialConsole.println(F("-- Resuming message output"));
  playbackEngine.prepareResume();
  publishMessage();
}

void Application::clearMessage() {
  outputController.setOutput(false);
  serialConsole.println(F("-- Message cleared"));
  messageStore.clearMessage();
  publishMessage();
}

void Application::beginMessageEdit() {
  outputController.setOutput(false);
  serialConsole.println(F("-- Data received on serial monitor\n"));
  playbackEngine.setEnabled(false);
}

void Application::finishMessageEdit() {
  publishMessage();
  skipPlaybackOnce_ = true;
}

void Application::setManualOutput(bool value) {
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
    localKeyActive_ = true;
    serialConsole.println(F("Manual mode"));
    setManualKeyState(manualControl.beginKeyMode());
    return true;
  }

  manualControl.sampleKey();
  if (manualControl.buttonDepressed()) {
    setManualKeyState(true);
  } else if (manualControl.buttonReleased()) {
    setManualKeyState(false);
  }
  // Preserve the legacy exit on pending serial input until mode-policy integration.
  if (serialConsole.available()) {
    serialConsole.println(F("Exiting manual mode"));
    localKeyActive_ = false;
  }
  return localKeyActive_;
}

bool Application::playbackInterrupted() {
  if (serviceLocalKey()) {
    return true;
  }

  if (configuration.transmitMode()) {
    while (serialConsole.available()) {
      if (!serialConsole.followerCommandPending()) {
        return true;
      }
      serialConsole.processInput();
    }
  } else if (configuration.radioEnabled()) {
    while (radioTransport.available()) {
      if (radioTransport.peekPacketType() != RadioTransport::TOKEN_FOLLOWER) {
        return true;
      }
      dispatchRadioPacket();
    }
  }
  return false;
}

void Application::serviceTransmitter() {

  if (!serialConsole.available()) {
  
    if (!skipPlaybackOnce_ && messageStore.messageLength() > 0) {
      playbackEngine.playMessage();
    }
    skipPlaybackOnce_ = false;

  } else {
    serialConsole.processInput();
  }
}

void Application::serviceReceiver() {
  if (radioTransport.available()) {
    dispatchRadioPacket();
  }
  playbackEngine.playMessage();
}

void Application::dispatchRadioPacket() {
  outputController.setErrorIndicator(false);
  switch (radioTransport.takePacket()) {
    case RadioTransport::TOKEN_MESSAGE: {
      outputController.setOutput(false);
      playbackEngine.setEnabled(false);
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
