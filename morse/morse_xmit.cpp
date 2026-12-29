/**
 */

#include "morse.h"

extern byte commBuffer[];

void clearCommBuffer(int tokenType) {
  commBuffer[0] = tokenType;
  for (int k = 1; k < CHUNK_SIZE; k++) {
    commBuffer[k] = 0;
  }
}

static bool writeRadioPacket() {
  if (!radio.write(commBuffer, COMM_BUFFER_SIZE)) {
    serialConsole.println(F("Radio TX failed"));
    return false;
  }
  return true;
}

void transmitInteger(int tokenType, uint32_t value) {
  if (!configuration.radioEnabled()) {
    return;
  }
  clearCommBuffer(tokenType);
  commBuffer[1] = (value >> 24) & 0xFF;
  commBuffer[2] = (value >> 16) & 0xFF;
  commBuffer[3] = (value >> 8) & 0xFF;
  commBuffer[4] = value & 0xFF;
  writeRadioPacket();
}

void transmitMessage() {
  playbackEngine.setEnabled(true);
  if (!configuration.radioEnabled()) {
    return;
  }
  serialConsole.println(F("-- Transmitting message"));
  clearCommBuffer(TOKEN_MESSAGE);
  const byte* message = messageStore.message();
  const int message_len = messageStore.messageLength();
  // An empty committed message needs only the empty termination chunk.
  for (int j = 0; message_len > 0 && j <= message_len; j++) { // include terminating 0
    byte b = message[j];
    int dest = (j % CHUNK_SIZE) + 1;
    commBuffer[dest] = b;
    if (0 == b || dest == CHUNK_SIZE) {
      if (!writeRadioPacket()) {
        return;
      }
      clearCommBuffer(TOKEN_MESSAGE);
      delay(100); // allow time for receiver to process packet before sending the next
    }
  }
  // write empty chunk to signal end of transmission
  clearCommBuffer(TOKEN_MESSAGE);
  writeRadioPacket();
}

uint32_t decodeInteger() {
  uint32_t value = commBuffer[1];
  value = (value << 8) | commBuffer[2];
  value = (value << 8) | commBuffer[3];
  value = (value << 8) | commBuffer[4];
  return value;
}

bool messageChanged = false;

void loop_XMIT() {

  if (manualControl.keyPressed()) {
    manualControl.runKeyMode();
  }
 
  if (!serialConsole.available()) {
  
    if (!messageChanged && messageStore.messageLength() > 0) {
      playbackEngine.playMessage();
    }
    messageChanged = false;

  } else if (serialConsole.processInput()) {
    messageChanged = true;
  }
}