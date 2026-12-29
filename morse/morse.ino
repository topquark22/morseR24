/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "morse.h"

void setup() {

  Serial.begin(Configuration::BAUD_RATE);

  // pushbutton
  pinMode(Configuration::PIN_BUTTON_, INPUT_PULLUP);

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

  const __FlashStringHelper* configError = configuration.begin();
  if (configError != nullptr) {
    enterFault(configError, false);
    return;
  }
  
#ifdef _MORSER24_USE_PWM
  initPWM();

  int pwm = getPWM();
  if (pwm < 255) {
    Serial.print(F("Warning: PWM = ")); Serial.println(pwm);
  }
#endif

  bool initializedBank;
  const __FlashStringHelper* storeError = messageStore.begin(initializedBank);
  if (initializedBank) {
    Serial.print(F("Initializing unused message bank "));
    Serial.println(configuration.msgBankId());
    Serial.print(F("-- speed set to "));
    Serial.println(Configuration::DEFAULT_DOT_MS);
    Serial.print(F("-- pause set to "));
    Serial.println(Configuration::DEFAULT_PAUSE_MS);
  }
  
  Serial.print(F("Message bank #"));
  Serial.println(configuration.msgBankId());

  if (storeError != nullptr) {
    enterFault(storeError);
    return;
  }

  if (configuration.radioEnabled()) {
    if (!setupRadio(configuration.deviceID(), (rf24_pa_dbm_e) configuration.power(), configuration.channel())) {
      return;
    }
  } else {
    Serial.println(F("Radio disabled"));
  }

  showSettings();
  if (configuration.transmitMode()) {
    if (configuration.radioEnabled()) {
      Serial.println(F("Configured as master\n"));
    } else {
      Serial.println(F("Configured as standalone\n"));
    }
    showInstructions();
  } else {
    Serial.println(F("Configured as slave\n"));
  }
}

void loop() {
  if (serviceFault()) {
    return;
  }
  if (configuration.transmitMode()) {
    loop_XMIT();
  } else {
    loop_RECV();
  }
}
