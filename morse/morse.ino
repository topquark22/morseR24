/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "morse.h"

void setup() {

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

void loop() {
  if (outputController.serviceFault()) {
    return;
  }
  if (configuration.transmitMode()) {
    loop_XMIT();
  } else {
    loop_RECV();
  }
}
