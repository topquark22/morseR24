/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "morse.h"
#include "Encoder.h"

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
  enableDisplay(false);
  outputController.latchFault(blink);
  Serial.print(F("FAULT: "));
  Serial.println(cause);
}

bool buttonPressed() {
  return !digitalRead(Configuration::PIN_BUTTON_);
}

bool displayEnabled = true;

void enableDisplay(bool enable) {
  displayEnabled = enable;
}

void displayMessage() {
  if (!displayEnabled || 0 == messageStore.messageLength()) {
    return;
  }
  if (outputController.logicalSignal()) {
    outputController.setOutput(false);
  }
  Encoder encoder;
  encoder.begin(messageStore.message(), messageStore.messageLength());
  const uint32_t dotDuration = messageStore.dotDuration();
  while (encoder.hasNextCharacter()) {

    if (buttonPressed()) {
        Serial.println(F("-- Entering test mode"));
        testRoutine(); // never returns
    }

    if (!configuration.transmitMode()) {
      // recv mode
      if (configuration.radioEnabled() && radio.available()) {
        // abort display when new message comes in
        break;
      }
    } else if (Serial.available()) {
      // abort display to allow entry of new message
      break;
    }

    Encoder::Event character = encoder.next();
    Serial.print((char)character.value);
    if (character.kind == Encoder::Kind::MODE_SWITCH) {
      continue;
    }

    bool invalidCharacter = character.kind == Encoder::Kind::INVALID_CHARACTER;
    if (invalidCharacter) {
      Serial.print(F("*"));
    }
    while (!encoder.atCharacterBoundary()) {
      Encoder::Event phase = encoder.next();
      uint32_t duration = phase.value * dotDuration;
      if (phase.kind == Encoder::Kind::MARK) {
        outputController.setOutput(true);
        delay(duration);
        outputController.setOutput(false);
      } else {
        if (invalidCharacter) {
          // The blocking diagnostic blink is the first T of the encoded silence.
          outputController.blinkRedLED(dotDuration);
          duration -= dotDuration;
          invalidCharacter = false;
        }
        delay(duration);
      }
    }
    if (encoder.offset() % (CONSOLE_WIDTH - 1) == 0) {
      Serial.println();
    }
  }
  Serial.println();
  delay(messageStore.pauseDuration());
};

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

void testRoutine() {
  Serial.println(F("Manual mode"));
  int prevValue = -1;
  while (1) {
    int value = buttonPressed();
    if (value != prevValue) {
      prevValue = value;
      outputController.setOutput(value);
      if (configuration.transmitMode()) {
        transmitInteger(TOKEN_MANUAL, value);
      }
    }
    delay(10);
    if (Serial.available()) {
      Serial.println(F("Exiting manual mode"));
      return;
    }
  }
}
