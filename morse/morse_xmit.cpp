/**
 */

#include "morse.h"

extern byte commBuffer[];

// single line of message read from serial console
const int LINE_SIZE = 64;
byte line[LINE_SIZE];
int line_len;

void showInstructions() {
  Serial.println(F("In-stream modifiers for text interpretation:"));
  Serial.println(F("    _  Morse (default)"));
  Serial.println(F("  $    Hexadecimal"));
  Serial.println(F("  #    Unary"));
  Serial.println(F("  %    Chess"));
  Serial.println();
  Serial.println(F("Timing commands:"));
  Serial.println(F("  *s<dot>"));
  Serial.println(F("      changes the dot duration (speed) to <dot> ms"));
  Serial.println(F("  *p<pause>"));
  Serial.println(F("      changes the inter-message pause to <pause> ms"));
  Serial.println();
  Serial.println(F("Manual control:"));
  Serial.println(F(" ^0   Sets output GPIO low"));
  Serial.println(F(" ^1   Sets output GPIO high"));
  Serial.println(F(" ^    Resumes message output. Syncs message with master"));
  Serial.println();
  Serial.println(F("Secondary output control:"));
  Serial.println(F(" >0   Disables output 2"));
  Serial.println(F(" >1   Enables output 2"));
}

/*
 * Parse a star command, either *s<num> or *p<num>
 */
uint32_t parseIntFromLine() {
  uint32_t res = 0;
  for (int i = 2; i < line_len; i++) {
    char c = line[i];
    if (c >= '0' && c <= '9') {
      uint32_t digit = c - '0';
      if (res > (UINT32_MAX - digit) / 10) {
        return 0;
      }
      res = res * 10 + digit;
    } else {
      return 0;
    }
  }
  return res;
}

void clearCommBuffer(int tokenType) {
  commBuffer[0] = tokenType;
  for (int k = 1; k < CHUNK_SIZE; k++) {
    commBuffer[k] = 0;
  }
}

void previewMessage() {
  const byte* text = messageStore.stagedMessage();
  for (int i = 0; i < messageStore.stagedLength(); i++) {
    Serial.print((char)text[i]);
    if ((i + 1) % (CONSOLE_WIDTH - 1) == 0) {
      Serial.println();
    }
  }
  Serial.println(F("<\n"));
}

static bool writeRadioPacket() {
  if (!radio.write(commBuffer, COMM_BUFFER_SIZE)) {
    Serial.println(F("Radio TX failed"));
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
  enableDisplay(true);
  if (!configuration.radioEnabled()) {
    return;
  }
  Serial.println(F("-- Transmitting message"));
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

void printLine() {
  for (int i = 0; i < line_len; i++) {
    Serial.print((char)line[i]);
  }
  Serial.println();
}

uint32_t decodeInteger() {
  uint32_t value = commBuffer[1];
  value = (value << 8) | commBuffer[2];
  value = (value << 8) | commBuffer[3];
  value = (value << 8) | commBuffer[4];
  return value;
}

/*
 * Read a line from serial console into line[]
 * 
 * sets line_len to number of characters read
 * returns false if a top-level star command exceeds the buffer
 */
bool readLine(bool topLevel) {
  while (!Serial.available()) {
  }
  line[0] = 0;
  line_len = 0;
  bool truncated = false;
  // Consume the rest of an overlong timing command in the current input burst.
  while (Serial.available() && (line_len < LINE_SIZE - 1 || (topLevel && line[0] == '*'))) {
    char c = Serial.read();
    if ('\n' != c && '\r' != c) {
      if (line_len < LINE_SIZE - 1) {
        line[line_len++] = c;
      } else {
        truncated = true;
      }
    }
    delay(10); // work around timing bug in Serial buffer
  }
  if (truncated || (line_len == LINE_SIZE - 1 && !(topLevel && line[0] == '*'))) {
    Serial.println(F("-- entry truncated\n"));
  }
  line[line_len] = 0;
  return !truncated;
}

// line starts with '^'
void processManualCommand() {
  if (0 == line[1]) {
    // "^" was entered
    Serial.println(F("-- Resuming message output"));
    outputController.setOutput(LOW); // in case of previous ^1 command
    delay(messageStore.spaceDuration()); // in case of previous ^1 command
    transmitMessage();
    return;
  }
  if (2 == line_len && ('0' == line[1] || '1' == line[1])) {
    byte value = line[1] - '0';
    enableDisplay(false);
    Serial.print(F("-- Turning output "));
    Serial.println(value ? "on" : "off");
    outputController.setOutput(value);
    transmitInteger(TOKEN_MANUAL, value);
  } else {
    Serial.println(F("-- Invalid manual command"));
  }
}

// line starts with '>'
void processFollowerCommand() {
  if (2 == line_len && ('0' == line[1] || '1' == line[1])) {
    byte value = line[1] - '0';
    Serial.print(F("-- "));
    Serial.print(value ? "Enabling" : "Disabling");
    Serial.println(F(" secondary output"));
    setFollow(value);
    transmitInteger(TOKEN_FOLLOWER, value);
  } else {
    Serial.println(F("-- Invalid secondary output control command"));
  }
}

void processStarCommand() {
  if ('s' == line[1]) { // speed change
    uint32_t speed = parseIntFromLine();
    if (setSpeed(speed)) {
      transmitInteger(TOKEN_SPEED, messageStore.dotDuration());
    }
  } else if ('p' == line[1]) { // pause change
    uint32_t pause = parseIntFromLine();
    if (setPause(pause)) {
      transmitInteger(TOKEN_PAUSE, messageStore.pauseDuration());
    }
  } else {
    Serial.println(F("-- Invalid star command"));
  }
}

bool messageChanged = false;

void loop_XMIT() {

  if (buttonPressed()) {
    testRoutine();
  }
 
  if (!Serial.available()) {
  
    if (!messageChanged && messageStore.messageLength() > 0) {
      displayMessage();
    }
    messageChanged = false;

  } else { // Serial available

    bool lineRead = readLine(true);
    
    if (0 == line_len) {
      outputController.setOutput(false);
      Serial.println(F("-- Message cleared"));
      messageStore.clearMessage();
      transmitMessage();
      return;
    }

    if ('^' == line[0]) {
      processManualCommand();
      return;
    }
    
    if ('>' == line[0]) {
      processFollowerCommand();
      return;
    }

    if ('*' == line[0]) {
      if (lineRead) {
        processStarCommand();
      }
      return;
    }

    outputController.setOutput(false);
    Serial.println(F("-- Data received on serial monitor\n"));

    enableDisplay(false);
    messageChanged = true;
    messageStore.beginStaging(MessageStore::Stage::SERIAL_INPUT);

    Serial.print(F("-- Append to message (max "));
    Serial.print(LINE_SIZE - 1, DEC);
    Serial.println(F(" chars per line.) Blank line commits message\n"));

    while (true) {
      if (line_len == 0) {
        if (messageStore.stagedLength() > 0 && messageStore.commitStaged()) {
          break;
        }
        Serial.println(F("-- Enter a nonempty message"));
      } else if (!lineRead || !messageStore.appendStaged(line, line_len)) {
        messageStore.beginStaging(MessageStore::Stage::SERIAL_INPUT);
        Serial.println(F("Invalid message; entry cleared. Enter message from the beginning."));
      } else {
        previewMessage();
        if (messageStore.stagedLength() == MessageStore::MAX_SERIAL_LENGTH) {
          Serial.println(F("-- Maximum message size reached; blank line commits message"));
        }
      }
      lineRead = readLine();
    }
    transmitMessage();
  }
}