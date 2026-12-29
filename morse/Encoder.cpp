#include "Encoder.h"

#ifdef __AVR__
#include <avr/pgmspace.h>
#endif

namespace {
struct MorsePattern {
  uint8_t count;
  uint8_t bits;
};

// Letters, digits, then the five supported punctuation characters.
// A zero bit is a dot, a one bit a dash; consume the most significant
// used bit first.
const MorsePattern MORSE_PATTERNS[]
#ifdef __AVR__
PROGMEM
#endif
= {
  {2, 0x01}, // A .-
  {4, 0x08}, // B -...
  {4, 0x0A}, // C -.-.
  {3, 0x04}, // D -..
  {1, 0x00}, // E .
  {4, 0x02}, // F ..-.
  {3, 0x06}, // G --.
  {4, 0x00}, // H ....
  {2, 0x00}, // I ..
  {4, 0x07}, // J .---
  {3, 0x05}, // K -.-
  {4, 0x04}, // L .-..
  {2, 0x03}, // M --
  {2, 0x02}, // N -.
  {3, 0x07}, // O ---
  {4, 0x06}, // P .--.
  {4, 0x0D}, // Q --.-
  {3, 0x02}, // R .-.
  {3, 0x00}, // S ...
  {1, 0x01}, // T -
  {3, 0x01}, // U ..-
  {4, 0x01}, // V ...-
  {3, 0x03}, // W .--
  {4, 0x09}, // X -..-
  {4, 0x0B}, // Y -.--
  {4, 0x0C}, // Z --..
  {5, 0x1F}, // 0 -----
  {5, 0x0F}, // 1 .----
  {5, 0x07}, // 2 ..---
  {5, 0x03}, // 3 ...--
  {5, 0x01}, // 4 ....-
  {5, 0x00}, // 5 .....
  {5, 0x10}, // 6 -....
  {5, 0x18}, // 7 --...
  {5, 0x1C}, // 8 ---..
  {5, 0x1E}, // 9 ----.
  {6, 0x15}, // . .-.-.-
  {6, 0x33}, // , --..--
  {6, 0x0C}, // ? ..--..
  {5, 0x12}, // / -..-.
  {6, 0x1A}, // @ .--.-.
};

static_assert(sizeof(MORSE_PATTERNS) / sizeof(MorsePattern) == 41,
              "Morse alphabet must match the existing supported characters");

uint8_t upperAscii(uint8_t c) {
  return 'a' <= c && c <= 'z' ? c - 'a' + 'A' : c;
}

MorsePattern morsePattern(uint8_t c) {
  uint8_t i;
  if ('A' <= c && c <= 'Z') {
    i = c - 'A';
  } else if ('0' <= c && c <= '9') {
    i = 26 + c - '0';
  } else {
    switch (c) {
      case '.': i = 36; break;
      case ',': i = 37; break;
      case '?': i = 38; break;
      case '/': i = 39; break;
      case '@': i = 40; break;
      default: return {0, 0};
    }
  }
#ifdef __AVR__
  return {pgm_read_byte(&MORSE_PATTERNS[i].count),
          pgm_read_byte(&MORSE_PATTERNS[i].bits)};
#else
  return MORSE_PATTERNS[i];
#endif
}

int8_t hexValue(uint8_t c) {
  if ('0' <= c && c <= '9') {
    return c - '0';
  }
  if ('A' <= c && c <= 'F') {
    return c - 'A' + 0xA;
  }
  return -1;
}
}

void Encoder::begin(const uint8_t* message, uint8_t length) {
  message_ = message;
  length_ = length;
  offset_ = 0;
  mode_ = Mode::MORSE;
  wordGapEligible_ = false;
  remainingMarks_ = 0;
  pattern_ = 0;
  trailingGap_ = 0;
  gap_ = 0;
}

bool Encoder::hasNextCharacter() const {
  return atCharacterBoundary() && message_ != nullptr &&
         offset_ < length_ && message_[offset_] != 0;
}

Encoder::Event Encoder::next() {
  if (gap_ > 0) {
    uint8_t units = gap_;
    gap_ = 0;
    return {Kind::SPACE, units};
  }
  if (remainingMarks_ > 0) {
    --remainingMarks_;
    uint8_t units = (pattern_ >> remainingMarks_) & 1 ? 3 : 1;
    gap_ = remainingMarks_ > 0 ? 1 : trailingGap_;
    return {Kind::MARK, units};
  }
  if (!hasNextCharacter()) {
    return {Kind::END_OF_MESSAGE, 0};
  }
  return nextCharacter();
}

void Encoder::setPattern(uint8_t count, uint8_t bits, uint8_t trailingGap) {
  remainingMarks_ = count;
  pattern_ = bits;
  trailingGap_ = trailingGap;
}

uint8_t Encoder::spaceUnits() const {
  switch (mode_) {
    case Mode::MORSE: return wordGapEligible_ ? 4 : 7;
    case Mode::CHESS: return 12;
    default: return 6;
  }
}

uint8_t Encoder::invalidUnits() const {
  switch (mode_) {
    case Mode::HEXADECIMAL: return 9;
    case Mode::CHESS: return 3;
    default: return 5;
  }
}

Encoder::Event Encoder::nextCharacter() {
  uint8_t c = message_[offset_++];
  switch (c) {
    case '_': mode_ = Mode::MORSE; return {Kind::MODE_SWITCH, c};
    case '$': mode_ = Mode::HEXADECIMAL; return {Kind::MODE_SWITCH, c};
    case '#': mode_ = Mode::UNARY; return {Kind::MODE_SWITCH, c};
    case '%': mode_ = Mode::CHESS; return {Kind::MODE_SWITCH, c};
  }

  if (c == ' ') {
    // Extend the trailing Morse gap to 7T only once; otherwise add a
    // full space for the current interpretation mode.
    gap_ = spaceUnits();
    wordGapEligible_ = false;
    return {Kind::DATA_CHARACTER, c};
  }

  wordGapEligible_ = false;
  uint8_t upper = upperAscii(c);
  switch (mode_) {
    case Mode::MORSE: {
      MorsePattern p = morsePattern(upper);
      if (p.count > 0) {
        setPattern(p.count, p.bits, 3);
        wordGapEligible_ = true;
        return {Kind::DATA_CHARACTER, c};
      }
      break;
    }
    case Mode::HEXADECIMAL: {
      int8_t n = hexValue(upper);
      if (n >= 0) {
        setPattern(4, n, 7);
        return {Kind::DATA_CHARACTER, c};
      }
      break;
    }
    case Mode::UNARY:
      if ('0' <= c && c <= '9') {
        // Zero is a single dash; other digits are that many dots.
        setPattern(c == '0' ? 1 : c - '0', c == '0' ? 1 : 0, 3);
        return {Kind::DATA_CHARACTER, c};
      }
      break;
    case Mode::CHESS:
      if ('A' <= upper && upper <= 'H') {
        setPattern(upper - 'A' + 1, 0, 4);
        return {Kind::DATA_CHARACTER, c};
      }
      if ('1' <= c && c <= '8') {
        setPattern(c - '0', 0, 7);
        return {Kind::DATA_CHARACTER, c};
      }
      break;
  }
  gap_ = invalidUnits();
  return {Kind::INVALID_CHARACTER, c};
}
