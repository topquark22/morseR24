#pragma once

#include <Arduino.h>

class SerialConsole {
public:
  static constexpr int CONSOLE_WIDTH = 80;

  void begin();
  // Ignore the optional LF after a CR, without waiting for another byte.
  bool available();

  void showSettings();
  void showInstructions();

  // Service a bounded portion of a command, or run the exclusive editor.
  // True only for an accepted mode-changing action.
  bool processInput();
  void playbackCharacter(char c, bool invalid);
  void playbackNewline();

  // Nonessential diagnostics can be skipped instead of waiting for UART capacity.
  bool canWrite(uint8_t count) { return Serial.availableForWrite() >= count; }

  // Keep the existing synchronous diagnostics behind the console interface.
  template<typename T> void print(T value) { Serial.print(value); }
  template<typename T> void print(T value, int base) { Serial.print(value, base); }
  template<typename T> void println(T value) { Serial.println(value); }
  void println() { Serial.println(); }

private:
  static constexpr uint8_t LINE_SIZE = 64;

  enum class LineResult : uint8_t {
    COMPLETE,
    TRUNCATED,
    INVALID
  };

  LineResult readLine(bool initialLine = false);
  void appendLineByte(byte c, LineResult& result);
  uint32_t parseIntFromLine();
  void previewMessage();
  bool processManualCommand();
  void processFollowerCommand();
  void processStarCommand();
  void editMessage(LineResult result);

  byte line_[LINE_SIZE] = {0};
  uint8_t lineLength_ = 0;
  bool skipLF_ = false;
  bool collectingCommand_ = false;
  LineResult commandResult_ = LineResult::COMPLETE;
};

extern SerialConsole serialConsole;
