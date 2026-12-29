/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "morse.h"
#include "morse_recv.h"

const int MAX_RECV_TIME = 1000;

extern RF24 radio;

extern byte commBuffer[];

/*
 * Append commBuffer bytes to message buffer
 * 
 * @return number of bytes appended, or -1 for an invalid packet
 */
int decodeCommBuffer() {
  if (commBuffer[0] != TOKEN_MESSAGE) {
    serialConsole.print(F("Expected message packet; got packet of type: "));
    serialConsole.println(commBuffer[0]);
    return -1;
  }
  int i;
  for (i = 0; i < CHUNK_SIZE && commBuffer[i + 1] > 0; i++) {
  }
  if (!messageStore.appendStaged(commBuffer + 1, i)) {
    serialConsole.println(F("Invalid received message representation"));
    return -1;
  }
  return i;
}

int messageRecvTimeout;

static void abortMessageReceive() {
  // The committed message is unchanged; discard staging and stay paused.
  messageStore.discardStaged();
  outputController.setErrorIndicator(true);
}

void receiveMessage() {
  outputController.setOutput(false);
  playbackEngine.setEnabled(false);
  serialConsole.println(F("-- Receiving message"));
  // first block already in buffer
  messageStore.beginStaging(MessageStore::Stage::RADIO);
  int bytesAppended = decodeCommBuffer();
  while (bytesAppended > 0) {
    messageRecvTimeout = 0;
    while (!radio.available() && messageRecvTimeout < MAX_RECV_TIME) {
      // wait for next packet
      delay(10);
      messageRecvTimeout += 10;
    }
    if (messageRecvTimeout >= MAX_RECV_TIME) {
      serialConsole.println(F("Partial message timeout error"));
      abortMessageReceive();
      return;
    }
    radio.read(commBuffer, COMM_BUFFER_SIZE);
    bytesAppended = decodeCommBuffer();
  }
  if (bytesAppended < 0 || !messageStore.commitStaged()) {
    abortMessageReceive();
    return;
  }
  playbackEngine.setEnabled(true);
}

static bool packetPending = false;

static void receiveFollower() {
  if (!setFollow(decodeInteger())) {
    serialConsole.println(F("Invalid follower packet value"));
    outputController.setErrorIndicator(true);
  }
}

bool radioPlaybackInterrupted() {
  while (!packetPending && radio.available()) {
    radio.read(commBuffer, COMM_BUFFER_SIZE);
    if (commBuffer[0] != TOKEN_FOLLOWER) {
      packetPending = true;
      break;
    }
    outputController.setErrorIndicator(false);
    receiveFollower();
  }
  return packetPending;
}

void loop_RECV() {
  if (packetPending || radio.available()) {
    outputController.setErrorIndicator(false);
    if (!packetPending) {
      radio.read(commBuffer, COMM_BUFFER_SIZE); // Read data from the nRF24L01
    }
    packetPending = false;
    switch (commBuffer[0]) {
      case TOKEN_MESSAGE: {
        receiveMessage();
        break;
      }
      case TOKEN_MANUAL: { // special case manual transmission
        uint32_t value = decodeInteger();
        if (value > 1) {
          serialConsole.println(F("Invalid manual packet value"));
          outputController.setErrorIndicator(true);
          break;
        }
        playbackEngine.setEnabled(false);
        manualControl.setRemoteState(value);
        break;
      }
      case TOKEN_SPEED: { // speed was transmitted
        if (!setSpeed(decodeInteger())) {
          outputController.setErrorIndicator(true);
        }
        break;
      }
      case TOKEN_PAUSE: { // pause was transmitted
        if (!setPause(decodeInteger())) {
          outputController.setErrorIndicator(true);
        }
        break;
      }
      case TOKEN_FOLLOWER: { // follower control command received
        receiveFollower();
        break;
      }
      default: { // invalid token in commBuffer[0]
        serialConsole.println(F("Invalid packet received"));
        outputController.setErrorIndicator(true);
      }
    }
  }
  playbackEngine.playMessage();
}