#pragma once

#include <stdint.h>

// Streaming, hardware-independent encoder. Timed events are in dot units;
// character and modifier events carry the original message byte.
class Encoder {
public:
  enum class Kind : uint8_t {
    END_OF_MESSAGE,
    DATA_CHARACTER,
    MODE_SWITCH,
    INVALID_CHARACTER,
    MARK,
    SPACE
  };

  struct Event {
    Kind kind;
    uint8_t value;
  };

  // Borrow the committed message, without copying it. Reset to Morse mode.
  void begin(const uint8_t* message, uint8_t length);

  // A character boundary allows the caller to check for an interruption.
  bool atCharacterBoundary() const { return remainingMarks_ == 0 && gap_ == 0; }
  bool hasNextCharacter() const;
  uint8_t offset() const { return offset_; }

  // Return one character event or one timed phase. Never reads a clock,
  // drives output, or scans ahead through consecutive modifiers.
  Event next();

private:
  enum class Mode : uint8_t {
    MORSE,
    HEXADECIMAL,
    UNARY,
    CHESS
  };

  Event nextCharacter();
  void setPattern(uint8_t count, uint8_t bits, uint8_t trailingGap);
  uint8_t spaceUnits() const;
  uint8_t invalidUnits() const;

  const uint8_t* message_ = nullptr;
  uint8_t length_ = 0;
  uint8_t offset_ = 0;
  Mode mode_ = Mode::MORSE;
  bool wordGapEligible_ = false;
  uint8_t remainingMarks_ = 0;
  uint8_t pattern_ = 0;
  uint8_t trailingGap_ = 0;
  uint8_t gap_ = 0;
};
