/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "morse.h"
#include "morse_recv.h"

const int MAX_RECV_TIME = 1000;

extern RF24 radio;

extern bool radioEnabled;

extern bool followerEnabled;

extern byte message[];
extern int message_len;

extern byte commBuffer[];

/*
 * Append commBuffer bytes to message buffer
 * 
 * @return number of bytes appended, or -1 for an invalid packet
 */
int decodeCommBuffer() {
  if (commBuffer[0] != TOKEN_MESSAGE) {
    Serial.print(F("Expected message packet; got packet of type: "));
    Serial.println(commBuffer[0]);
    return -1;
  }
  int i;
  for (i = 0; i < CHUNK_SIZE && commBuffer[i + 1] > 0; i++) {
    if (message_len >= MESSAGE_SIZE || (message_len == 0 && commBuffer[i + 1] == NOT_SET)) {
      Serial.println(F("Invalid received message representation"));
      return -1;
    }
    message[message_len++] = commBuffer[i + 1];
  }
  message[message_len] = 0;
  return i;
}

int messageRecvTimeout;

static void abortMessageReceive() {
  // No EEPROM write has occurred; restore the last committed message and stay paused.
  readMessageFromEEPROM();
  setErrorIndicator(true);
}

void receiveMessage() {
  setOutput(false);
  enableDisplay(false);
  Serial.println(F("-- Receiving message"));
  // first block already in buffer
  clearMessage();
  int bytesAppended = decodeCommBuffer();
  while (bytesAppended > 0) {
    messageRecvTimeout = 0;
    while (!radio.available() && messageRecvTimeout < MAX_RECV_TIME) {
      // wait for next packet
      delay(10);
      messageRecvTimeout += 10;
    }
    if (messageRecvTimeout >= MAX_RECV_TIME) {
      Serial.println(F("Partial message timeout error"));
      abortMessageReceive();
      return;
    }
    radio.read(commBuffer, COMM_BUFFER_SIZE);
    bytesAppended = decodeCommBuffer();
  }
  if (bytesAppended < 0) {
    abortMessageReceive();
    return;
  }
  writeMessageToEEPROM();
  enableDisplay(true);
}

void loop_RECV() {
  if (radio.available()) {
    setErrorIndicator(false);
    radio.read(commBuffer, COMM_BUFFER_SIZE); // Read data from the nRF24L01
    switch (commBuffer[0]) {
      case TOKEN_MESSAGE: {
        receiveMessage();
        break;
      }
      case TOKEN_MANUAL: { // special case manual transmission
        uint32_t value = decodeInteger();
        if (value > 1) {
          Serial.println(F("Invalid manual packet value"));
          setErrorIndicator(true);
          break;
        }
        enableDisplay(false);
        setOutput(value);
        break;
      }
      case TOKEN_SPEED: { // speed was transmitted
        if (!setSpeed(decodeInteger())) {
          setErrorIndicator(true);
        }
        break;
      }
      case TOKEN_PAUSE: { // pause was transmitted
        if (!setPause(decodeInteger())) {
          setErrorIndicator(true);
        }
        break;
      }
      case TOKEN_FOLLOWER: { // follower control command received
        uint32_t value = decodeInteger();
        if (value > 1) {
          Serial.println(F("Invalid follower packet value"));
          setErrorIndicator(true);
          break;
        }
        setFollow(value);
        break;
      }
      default: { // invalid token in commBuffer[0]
        Serial.println(F("Invalid packet received"));
        setErrorIndicator(true);
      }
    }
  }
  displayMessage();
}