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

using Type = RadioProtocol::FrameType;
using Result = RadioTransport::ReceiveResult;

static void checkTransmission(RadioTransport::TxResult result) {
  if (result == RadioTransport::TxResult::HARDWARE_FAULT) {
    application.enterFault(F("Radio not connected"));
  }
}

static void radioDiagnostic(const __FlashStringHelper* message) {
  // All receive diagnostics here fit within this amount of UART space.
  if (serialConsole.canWrite(48)) {
    serialConsole.println(message);
  }
}

static void radioError(const __FlashStringHelper* message) {
  radioDiagnostic(message);
  outputController.setErrorIndicator(true);
}

void Application::begin() {

  serialConsole.begin();

  manualControl.begin();
  const bool startupKeyPressed = manualControl.keyPressed();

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

  // Preserve startup-held key intent, but use the current key level.
  manualControl.begin();
  if (startupKeyPressed || manualControl.keyPressed()) {
    enterLocalKey();
  }
}

void Application::service() {
  if (outputController.serviceFault()) {
    return;
  }
  outputController.serviceStatus();
  manualControl.sampleKey();
  if (configuration.transmitMode()) {
    serviceTransmitter();
  } else {
    serviceLocalKey();
    if (!localKeyActive()) {
      serviceReceiver();
    }
  }
}

void Application::enterFault(const __FlashStringHelper* cause, bool blink) {
  if (outputController.faultActive()) {
    return;
  }
  setMode(Mode::FAULT);
  outputController.latchFault(blink);
  serialConsole.print(F("FAULT: "));
  serialConsole.println(cause);
}

/*
   Sets the duration of 1 dot in ms
*/
bool Application::setSpeed(uint32_t t_dot_ms, Source source) {
  if (!MessageStore::isSafeDotDuration(t_dot_ms)) {
    if (source == Source::SERIAL_INPUT || serialConsole.canWrite(48)) {
      serialConsole.println(F("Invalid speed"));
    }
    return false;
  }
  const bool restart = playbackEngine.enabled() && mode_ == Mode::PLAYBACK;
  if (restart) {
    playbackEngine.cancelCycle();
  }
  messageStore.setSpeed(t_dot_ms);
  if (source == Source::SERIAL_INPUT || serialConsole.canWrite(48)) {
    if (source == Source::RADIO_PACKET) {
      serialConsole.println();
    }
    serialConsole.print(F("-- speed set to "));
    serialConsole.println(messageStore.dotDuration());
  }
  if (source == Source::SERIAL_INPUT) {
    checkTransmission(radioTransport.transmitControl(Type::SPEED, messageStore.dotDuration()));
  }
  if (restart && !outputController.faultActive()) {
    playbackEngine.restartAfterPause();
  }
  return true;
}

bool Application::setPause(uint32_t t_pause_ms, Source source) {
  if (!MessageStore::isSafePauseDuration(t_pause_ms)) {
    if (source == Source::SERIAL_INPUT || serialConsole.canWrite(48)) {
      serialConsole.println(F("Invalid pause"));
    }
    return false;
  }
  const bool restart = playbackEngine.enabled() && mode_ == Mode::PLAYBACK;
  if (restart) {
    playbackEngine.cancelCycle();
  }
  messageStore.setPause(t_pause_ms);
  if (source == Source::SERIAL_INPUT || serialConsole.canWrite(48)) {
    if (source == Source::RADIO_PACKET) {
      serialConsole.println();
    }
    serialConsole.print(F("-- pause set to "));
    serialConsole.println(messageStore.pauseDuration());
  }
  if (source == Source::SERIAL_INPUT) {
    checkTransmission(radioTransport.transmitControl(Type::PAUSE, messageStore.pauseDuration()));
  }
  if (restart && !outputController.faultActive()) {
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
    checkTransmission(radioTransport.transmitControl(Type::FOLLOWER, follow));
  } else {
    radioDiagnostic(follow ? F("\n-- Enabling secondary output") : F("\n-- Disabling secondary output"));
  }
  return true;
}

void Application::setMode(Mode mode) {
  if (localKeyActive() && mode != Mode::LOCAL_KEY) {
    serialConsole.println(F("Exiting manual mode"));
  }
  if (mode_ == Mode::RECEIVING && mode != Mode::RECEIVING) {
    radioTransport.cancelReceive();
  }
  if (mode != Mode::LOCAL_KEY && mode != Mode::LOCAL_SERIAL) {
    manualRefreshTimer_.stop();
  }
  mode_ = mode;
  syncAfterPause_ = false;
  playbackEngine.setEnabled(mode == Mode::PLAYBACK);
}

void Application::publishMessage() {
  setMode(Mode::PLAYBACK);
  checkTransmission(radioTransport.transmitMessage());
}

void Application::resumeMessage() {
  const bool sendOff = configuration.role() == Configuration::Role::MASTER &&
                       localManualActive() && outputController.logicalSignal();
  setMode(Mode::PLAYBACK);
  outputController.setOutput(false);
  if (sendOff) {
    checkTransmission(radioTransport.transmitControl(Type::MANUAL_SET, false));
    if (outputController.faultActive()) {
      return;
    }
  }
  serialConsole.println(F("-- Resuming message output"));
  playbackEngine.restartAfterPause();
  syncAfterPause_ = messageStore.messageLength() > 0;
  if (!syncAfterPause_) {
    checkTransmission(radioTransport.transmitMessage());
  }
}

void Application::clearMessage() {
  setMode(Mode::EDITING);
  outputController.setOutput(false);
  serialConsole.println(F("-- Message cleared"));
  messageStore.clearMessage();
  publishMessage();
}

void Application::beginMessageEdit() {
  setMode(Mode::EDITING);
  outputController.setOutput(false);
  serialConsole.println(F("-- Data received on serial monitor\n"));
}

void Application::finishMessageEdit() {
  publishMessage();
  // Ignore key transitions during the exclusive editor.
  manualControl.begin();
}

void Application::setManualOutput(bool value) {
  setMode(Mode::LOCAL_SERIAL);
  serialConsole.print(F("-- Turning output "));
  serialConsole.println(value ? "on" : "off");
  setManualKeyState(value);
}

void Application::setManualKeyState(bool value) {
  manualControl.setState(value);
  if (configuration.role() == Configuration::Role::MASTER) {
    checkTransmission(radioTransport.transmitControl(Type::MANUAL_SET, value));
    if (!outputController.faultActive()) {
      manualRefreshTimer_.start();
    }
  }
}

void Application::enterLocalKey() {
  setMode(Mode::LOCAL_KEY);
  serialConsole.println(F("Manual mode"));
  setManualKeyState(manualControl.keyPressed());
}

void Application::serviceLocalKey() {
  if (manualControl.keyDepressed()) {
    if (localKeyActive()) {
      setManualKeyState(true);
    } else {
      enterLocalKey();
    }
  } else if (localKeyActive() && manualControl.keyReleased()) {
    setManualKeyState(false);
  }
}

bool Application::localManualActive() const {
  return mode_ == Mode::LOCAL_KEY || mode_ == Mode::LOCAL_SERIAL;
}

bool Application::remoteManualOn() const {
  return mode_ == Mode::REMOTE_MANUAL && outputController.logicalSignal();
}

void Application::serviceManualRefresh() {
  if (manualRefreshTimer_.expired()) {
    checkTransmission(radioTransport.transmitControl(Type::MANUAL_REFRESH, outputController.logicalSignal()));
    if (!outputController.faultActive()) {
      // Start from the current time; never catch up by sending stale refreshes.
      manualRefreshTimer_.restart();
    }
  }
}

void Application::setRemoteManual(bool value) {
  setMode(Mode::REMOTE_MANUAL);
  manualControl.setState(value);
  if (value) {
    remoteWatchdog_.kick();
  }
}

void Application::serviceRemoteTimeout() {
  if (remoteManualOn() && remoteWatchdog_.expired()) {
    manualControl.setState(false);
    setMode(Mode::PAUSED);
    radioError(F("Remote manual-control timeout"));
  }
}

void Application::serviceTransmitter() {
  // An accepted serial mode change wins over a simultaneous key event.
  const bool modeChanged = serialConsole.available() && serialConsole.processInput();
  if (outputController.faultActive()) {
    return;
  }
  if (!modeChanged) {
    serviceLocalKey();
  }
  serviceManualRefresh();
  if (playbackEngine.service() && syncAfterPause_) {
    syncAfterPause_ = false;
    checkTransmission(radioTransport.transmitMessage());
  }
}

void Application::serviceReceiver() {
  serviceRemoteTimeout();
  const RadioTransport::ReceiveEvent event = radioTransport.serviceReceive();
  // A read may cross the watchdog deadline; don't accept a late ON refresh.
  serviceRemoteTimeout();
  switch (event.result) {
    case Result::MESSAGE_STARTED:
      setMode(Mode::RECEIVING);
      outputController.setOutput(false);
      radioDiagnostic(F("-- Receiving message"));
      break;
    case Result::MESSAGE_COMMITTED:
      setMode(Mode::PLAYBACK);
      break;
    case Result::MESSAGE_TIMEOUT:
      setMode(Mode::PAUSED);
      radioError(F("Partial message timeout error"));
      break;
    case Result::MESSAGE_FAILED:
      setMode(Mode::PAUSED);
      radioError(F("Invalid received message"));
      break;
    case Result::INVALID_PACKET:
      radioError(F("Invalid packet received"));
      break;
    case Result::CONTROL:
      switch (event.type) {
        case Type::MANUAL_SET:
          setRemoteManual(event.value);
          radioDiagnostic(event.value ? F("\n-- Turning output on") : F("\n-- Turning output off"));
          break;
        case Type::MANUAL_REFRESH:
          if (event.value) {
            if (remoteManualOn()) {
              remoteWatchdog_.kick();
            }
          } else if (remoteManualOn() || mode_ == Mode::PLAYBACK) {
            // Recover a missed OFF, but do not interrupt an active assembly
            // or change an already paused or remote-OFF state.
            setRemoteManual(false);
          }
          break;
        case Type::SPEED:
          if (!setSpeed(event.value, Source::RADIO_PACKET)) {
            outputController.setErrorIndicator(true);
          }
          break;
        case Type::PAUSE:
          if (!setPause(event.value, Source::RADIO_PACKET)) {
            outputController.setErrorIndicator(true);
          }
          break;
        case Type::FOLLOWER:
          setFollow(event.value, Source::RADIO_PACKET);
          break;
        default:
          break;
      }
      break;
    case Result::NONE:
      break;
  }
  // Settings may entail a synchronous EEPROM write or console diagnostic.
  serviceRemoteTimeout();
  playbackEngine.service();
}
