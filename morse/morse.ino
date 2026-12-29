/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "morse.h"

bool transmitMode;

bool radioEnabled;

bool followerEnabled = false;

uint8_t msgBankId;
// offset into EEPROM where message is stored
uint16_t msgBankAddr;

void setup() {

  Serial.begin(BAUD_RATE);

  // pushbutton
  pinMode(PIN_BUTTON_, INPUT_PULLUP);

  // configuration jumpers
  pinMode(PIN_DISABLE_, INPUT_PULLUP);
  pinMode(PIN_XRMODE, INPUT_PULLUP);
  pinMode(PIN_ID1, INPUT_PULLUP);
  pinMode(PIN_ID2, INPUT_PULLUP);
  pinMode(PIN_CH10, INPUT_PULLUP);
  pinMode(PIN_CH20, INPUT_PULLUP);
  pinMode(PIN_PWR2, INPUT_PULLUP);
  pinMode(PIN_PWR1, INPUT_PULLUP);
  
  // Establish logical OFF before enabling the output drivers.
  digitalWrite(PIN_OUT, LOW);
  digitalWrite(PIN_OUT_, HIGH);
  digitalWrite(PIN_OUT2, LOW);
  digitalWrite(PIN_RED, LOW);

  // Indicator LEDs
  pinMode(PIN_RED, OUTPUT); // Red (error condition)
  pinMode(PIN_OUT, OUTPUT); // Green (transmitted/received data)
  pinMode(PIN_OUT_, OUTPUT); // inverted Green (transmitted/received data)
  pinMode(PIN_OUT2, OUTPUT); // output follower (can be enabled/disabled)

  radioEnabled = digitalRead(PIN_DISABLE_);
  transmitMode = digitalRead(PIN_XRMODE);

  if (!radioEnabled && !transmitMode) {
    enterFault(F("Unsupported configuration: slave mode with radio disabled"), false);
    return;
  }

  msgBankId =  2 * !digitalRead(PIN_ID2) + !digitalRead(PIN_ID1);
  msgBankAddr = MSG_BANK_SIZE * msgBankId;

  int channel = 0;
  uint64_t deviceID = 0;
  rf24_pa_dbm_e power = RF24_PA_MIN;
  if (radioEnabled) {
    if (CHANNEL_BASE < 0 || CHANNEL_BASE > 125) {
      enterFault(F("Invalid radio channel base"), false);
      return;
    }
    channel = (int) CHANNEL_BASE + 10 * digitalRead(PIN_CH10) + 20 * digitalRead(PIN_CH20);
    if (channel > 125) {
      enterFault(F("Invalid radio channel"), false);
      return;
    }
    if (DEVICE_ID_BASE > 0xFFFFFFFFFFULL - msgBankId) {
      enterFault(F("Invalid radio device ID"), false);
      return;
    }
    deviceID = DEVICE_ID_BASE + msgBankId;
    power = (rf24_pa_dbm_e) (2 * digitalRead(PIN_PWR2) + digitalRead(PIN_PWR1));
  }
  
#ifdef _MORSER24_USE_PWM
  initPWM();

  int pwm = getPWM();
  if (pwm < 255) {
    Serial.print(F("Warning: PWM = ")); Serial.println(pwm);
  }
#endif

  prepareDevice();
  
  Serial.print(F("Message bank #"));
  Serial.println(msgBankId);

  if (!readSpeedFromEEPROM() || !readPauseFromEEPROM() || !readFollowFromEEPROM()) {
    return;
  }
  readMessageFromEEPROM();

  if (radioEnabled) {
    if (!setupRadio(deviceID, power, channel)) {
      return;
    }
  } else {
    Serial.println(F("Radio disabled"));
  }

  showSettings();
  if (transmitMode) {
    if (radioEnabled) {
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
  if (transmitMode) {
    loop_XMIT();
  } else {
    loop_RECV();
  }
}
