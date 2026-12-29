/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "morse.h"

byte commBuffer[COMM_BUFFER_SIZE];

RF24 radio(Configuration::PIN_CE, Configuration::PIN_CSN, Configuration::SPI_SPEED);

void showSettings() {
  Serial.print(F("Dot duration: "));
  Serial.print(messageStore.dotDuration());
  Serial.println(F(" ms"));
  Serial.print(F("Pause duration: "));
  Serial.print(messageStore.pauseDuration());
  Serial.println(F(" ms"));
  Serial.println();
}

bool setupRadio(uint64_t deviceID, rf24_pa_dbm_e power, uint8_t channel) {

  Serial.print(F("Radio starting as device ID 0x"));
  for (int shift = 32; shift >= 0; shift -= 8) {
    byte octet = (deviceID >> shift) & 0xFF;
    if (octet < 0x10) {
      Serial.print('0');
    }
    Serial.print(octet, HEX);
  }
  Serial.println();

 // power 0=RF24_PA_MIN, 1=RF24_PA_LOW, 2=RF24_PA_HIGH, 3=RF24_PA_MAX

  Serial.print(F("Power set to ")); Serial.println(power);

  Serial.print(F("Channel set to "));
  Serial.println(channel);

  if (!radio.begin()) {
    enterFault(F("Radio initialization failed; check radio connection"));
    return false;
  }

  if (!radio.isChipConnected()) {
    enterFault(F("Radio not connected"));
    return false;
  }

  // Data rate: Can set to RF24_1MBPS, RF24_2MBPS, RF24_250KBPS (nRF24L01+ only)
  if (!radio.setDataRate(RF24_1MBPS)) {
    enterFault(F("Radio data rate configuration failed"));
    return false;
  }
  
  radio.setPALevel(power);
  radio.setChannel(channel);

  // The radio link is one-way; disable hardware acknowledgments and retries.
  radio.setAutoAck(false);
  radio.setRetries(0, 0);

  if (configuration.transmitMode()) {
    radio.openWritingPipe(deviceID); // Get NRF24L01 ready to transmit
    radio.stopListening();
  } else { // recv mode
    radio.openReadingPipe(1, deviceID); // Get NRF24L01 ready to receive
    radio.startListening(); // Listen to see if information received
  }

  outputController.blinkRadioStartup(configuration.transmitMode());
  return true;
}

void enterFault(const __FlashStringHelper* cause, bool blink) {
  if (outputController.faultActive()) {
    return;
  }
  playbackEngine.setEnabled(false);
  outputController.latchFault(blink);
  Serial.print(F("FAULT: "));
  Serial.println(cause);
}

/*
   Sets the duration of 1 dot in ms
*/
bool setSpeed(uint32_t t_dot_ms) {
  if (!messageStore.setSpeed(t_dot_ms)) {
    Serial.println(F("Invalid speed"));
    return false;
  }
  Serial.print(F("-- speed set to "));
  Serial.println(messageStore.dotDuration());
  return true;
}

bool setPause(uint32_t t_pause_ms) {
  if (!messageStore.setPause(t_pause_ms)) {
    Serial.println(F("Invalid pause"));
    return false;
  }
  Serial.print(F("-- pause set to "));
  Serial.println(messageStore.pauseDuration());
  return true;
}

bool setFollow(uint32_t follow) {
  if (follow > 1) {
    return false;
  }
  // Apply the accepted output change before the synchronous EEPROM write.
  outputController.setFollower(follow != 0);
  return messageStore.setFollow(follow);
}
