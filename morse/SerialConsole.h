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

  // Process one complete command or run the exclusive blocking editor.
  // True only when a replacement message has been committed.
  bool processInput();

  // Keep the existing synchronous diagnostics behind the console interface.
  template<typename T> void print(T value) { Serial.print(value); }
  template<typename T> void print(T value, int base) { Serial.print(value, base); }
  template<typename T> void println(T value) { Serial.println(value); }
  void println() { Serial.println(); }

private:
  static constexpr uint8_t LINE_SIZE = 64;

  bool readLine();
  uint32_t parseIntFromLine();
  void previewMessage();
  void processManualCommand();
  void processFollowerCommand();
  void processStarCommand();
  void editMessage(bool lineRead);

  byte line_[LINE_SIZE] = {0};
  uint8_t lineLength_ = 0;
  bool skipLF_ = false;
};

extern SerialConsole serialConsole;
