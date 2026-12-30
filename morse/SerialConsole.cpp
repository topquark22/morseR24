#include "SerialConsole.h"
#include "Application.h"
#include "Configuration.h"
#include "MessageStore.h"

SerialConsole serialConsole;

void SerialConsole::begin() {
  Serial.begin(Configuration::BAUD_RATE);
}

bool SerialConsole::available() {
  if (!Serial.available()) {
    return false;
  }
  if (skipLF_) {
    skipLF_ = false;
    if (Serial.peek() == '\n') {
      Serial.read();
      return Serial.available() != 0;
    }
  }
  return true;
}

bool SerialConsole::followerCommandPending() {
  return Serial.peek() == '>';
}

// Blocking collection of one complete line. Keep at most 63 data bytes,
// discard any suffix through its delimiter, and distinguish truncation
// from invalid data.
SerialConsole::LineResult SerialConsole::readLine(bool initialLine) {
  lineLength_ = 0;
  LineResult result = LineResult::COMPLETE;
  while (true) {
    while (!available()) {
    }
    byte c = Serial.read();
    if ('\n' == c || '\r' == c) {
      skipLF_ = ('\r' == c);
      break;
    }
    if (initialLine) {
      if ('^' != c && '>' != c && '*' != c) {
        application.beginMessageEdit();
      }
      initialLine = false;
    }
    if (c == 0) {
      result = LineResult::INVALID;
    }
    if (result == LineResult::INVALID) {
      continue;
    }
    if (lineLength_ == LINE_SIZE - 1) {
      result = LineResult::TRUNCATED;
    } else {
      line_[lineLength_++] = c;
    }
  }
  line_[lineLength_] = 0;
  return result;
}

void SerialConsole::showSettings() {
  Serial.print(F("Dot duration: "));
  Serial.print(messageStore.dotDuration());
  Serial.println(F(" ms"));
  Serial.print(F("Pause duration: "));
  Serial.print(messageStore.pauseDuration());
  Serial.println(F(" ms"));
  Serial.println();
}

void SerialConsole::showInstructions() {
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
uint32_t SerialConsole::parseIntFromLine() {
  uint32_t res = 0;
  for (int i = 2; i < lineLength_; i++) {
    char c = line_[i];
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

void SerialConsole::previewMessage() {
  const byte* text = messageStore.stagedMessage();
  for (int i = 0; i < messageStore.stagedLength(); i++) {
    Serial.print((char)text[i]);
    if ((i + 1) % (CONSOLE_WIDTH - 1) == 0) {
      Serial.println();
    }
  }
  Serial.println(F("<\n"));
}

// line starts with '^'
void SerialConsole::processManualCommand() {
  if (1 == lineLength_) {
    // "^" was entered
    application.resumeMessage();
    return;
  }
  if (2 == lineLength_ && ('0' == line_[1] || '1' == line_[1])) {
    byte value = line_[1] - '0';
    application.setManualOutput(value);
  } else {
    Serial.println(F("-- Invalid manual command"));
  }
}

// line starts with '>'
void SerialConsole::processFollowerCommand() {
  if (2 == lineLength_ && ('0' == line_[1] || '1' == line_[1])) {
    byte value = line_[1] - '0';
    application.setFollow(value, Application::Source::SERIAL_INPUT);
  } else {
    Serial.println();
    Serial.println(F("-- Invalid secondary output control command"));
  }
}

void SerialConsole::processStarCommand() {
  if ('s' == line_[1]) { // speed change
    uint32_t speed = parseIntFromLine();
    application.setSpeed(speed, Application::Source::SERIAL_INPUT);
  } else if ('p' == line_[1]) { // pause change
    uint32_t pause = parseIntFromLine();
    application.setPause(pause, Application::Source::SERIAL_INPUT);
  } else {
    Serial.println(F("-- Invalid star command"));
  }
}

void SerialConsole::processInput() {
  LineResult result = readLine(true);

  if (result == LineResult::COMPLETE && lineLength_ == 0) {
    application.clearMessage();
    return;
  }

  if ('^' != line_[0] && '>' != line_[0] && '*' != line_[0]) {
    editMessage(result);
    return;
  }

  if (result != LineResult::COMPLETE) {
    if ('>' == line_[0]) {
      Serial.println();
    }
    Serial.println(F("-- Invalid command line"));
    return;
  }

  if ('^' == line_[0]) {
    processManualCommand();
  } else if ('>' == line_[0]) {
    processFollowerCommand();
  } else {
    processStarCommand();
  }
}

void SerialConsole::editMessage(LineResult result) {
  messageStore.beginStaging(MessageStore::Stage::SERIAL_INPUT);

  Serial.print(F("-- Append to message (max "));
  Serial.print(LINE_SIZE - 1, DEC);
  Serial.println(F(" chars per line.) Blank line commits message\n"));

  while (true) {
    const uint8_t remaining = MessageStore::MAX_SERIAL_LENGTH - messageStore.stagedLength();
    const uint8_t count = lineLength_ > remaining ? remaining : lineLength_;
    if (result == LineResult::COMPLETE && lineLength_ == 0) {
      if (messageStore.stagedLength() == 0) {
        Serial.println(F("-- Message cleared"));
        messageStore.clearMessage();
        break;
      }
      if (messageStore.commitStaged()) {
        break;
      }
      messageStore.beginStaging(MessageStore::Stage::SERIAL_INPUT);
      Serial.println(F("Invalid message; entry cleared. Enter message from the beginning."));
    } else if (remaining == 0) {
      Serial.println(F("-- Maximum message size reached; input ignored. Blank line commits message"));
    } else if (result == LineResult::INVALID || !messageStore.appendStaged(line_, count)) {
      messageStore.beginStaging(MessageStore::Stage::SERIAL_INPUT);
      Serial.println(F("Invalid message; entry cleared. Enter message from the beginning."));
    } else {
      if (result == LineResult::TRUNCATED) {
        Serial.println(F("-- entry truncated to 63 characters"));
      }
      if (count < lineLength_) {
        Serial.println(F("-- message truncated to 239 characters"));
      }
      previewMessage();
      if (messageStore.stagedLength() == MessageStore::MAX_SERIAL_LENGTH) {
        Serial.println(F("-- Maximum message size reached; blank line commits message"));
      }
    }
    result = readLine();
  }
  application.finishMessageEdit();
}
