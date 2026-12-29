#pragma once

#include <Arduino.h>
#include "Configuration.h"

class MessageStore {
public:
  // Fixed EEPROM layout: 240 text bytes, three little-endian uint32_t fields,
  // and four unused bytes in each 256-byte bank.
  static constexpr uint8_t MESSAGE_SIZE = 240;
  static constexpr uint8_t MAX_SERIAL_LENGTH = MESSAGE_SIZE - 1;
  static constexpr uint16_t OFFSET_ADDR_SPEED = 0xF0;
  static constexpr uint16_t OFFSET_ADDR_PAUSE = 0xF4;
  static constexpr uint16_t OFFSET_ADDR_FOLLOW = 0xF8;

  static_assert(Configuration::MSG_BANK_SIZE == 0x100 &&
                MESSAGE_SIZE == 0xF0 && OFFSET_ADDR_SPEED == 0xF0 &&
                OFFSET_ADDR_PAUSE == 0xF4 && OFFSET_ADDR_FOLLOW == 0xF8,
                "Existing EEPROM layout must not change");

  enum class Stage : uint8_t {
    NONE,
    SERIAL_INPUT,
    RADIO
  };

  // Load the selected bank, initializing it only if unused.
  // Return a specific fault cause, or nullptr on success.
  const __FlashStringHelper* begin(bool& initializedBank);

  const byte* message() const { return message_; }
  uint8_t messageLength() const { return messageLength_; }
  uint32_t dotDuration() const { return dot_; }
  uint32_t dashDuration() const { return 3 * dot_; }
  uint32_t spaceDuration() const { return 6 * dot_; }
  uint32_t pauseDuration() const { return pause_; }
  bool followerEnabled() const { return follower_; }

  // Settings changes validate against the existing settings and persist only
  // the corresponding field when accepted.
  bool setSpeed(uint32_t dot);
  bool setPause(uint32_t pause);
  bool setFollow(uint32_t follow);

  // Serial and radio entry share one staging buffer. Rejected appends discard
  // the staged replacement; the committed message is untouched.
  void beginStaging(Stage stage);
  bool appendStaged(const byte* data, size_t length);
  const byte* stagedMessage() const { return staging_; }
  uint8_t stagedLength() const { return stagedLength_; }
  void discardStaged();
  bool commitStaged();
  void clearMessage();

private:
  static constexpr uint8_t NOT_SET = 0xFF; // erased-bank sentinel

  static bool isSafeDotDuration(uint32_t dot);
  static bool isValidTimingChange(uint32_t dot, uint32_t pause);
  static uint32_t readIntFromEEPROM(uint16_t offset);
  static void writeIntToEEPROM(uint16_t offset, uint32_t value);
  void readMessageFromEEPROM();
  void writeMessageToEEPROM() const;

  byte message_[MESSAGE_SIZE + 1] = {0};
  byte staging_[MESSAGE_SIZE + 1] = {0};
  uint8_t messageLength_ = 0;
  uint8_t stagedLength_ = 0;
  Stage stage_ = Stage::NONE;
  uint32_t dot_ = Configuration::DEFAULT_DOT_MS;
  uint32_t pause_ = Configuration::DEFAULT_PAUSE_MS;
  bool follower_ = Configuration::DEFAULT_FOLLOWER;
};

extern MessageStore messageStore;
