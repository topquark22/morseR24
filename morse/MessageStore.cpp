#include <EEPROM.h>
#include <string.h>
#include "MessageStore.h"

MessageStore messageStore;

const __FlashStringHelper* MessageStore::begin(bool& initializedBank) {
  discardStaged();
  initializedBank = NOT_SET == EEPROM.read(configuration.msgBankAddr());
  if (initializedBank) {
    // Mark the bank initialized only after writing the default settings.
    writeIntToEEPROM(OFFSET_ADDR_SPEED, Configuration::DEFAULT_DOT_MS);
    writeIntToEEPROM(OFFSET_ADDR_PAUSE, Configuration::DEFAULT_PAUSE_MS);
    writeIntToEEPROM(OFFSET_ADDR_FOLLOW, Configuration::DEFAULT_FOLLOWER);
    EEPROM.update(configuration.msgBankAddr(), 0);
  }

  uint32_t dot = readIntFromEEPROM(OFFSET_ADDR_SPEED);
  if (!isSafeDotDuration(dot)) {
    return F("Invalid EEPROM dot duration");
  }
  uint32_t pause = readIntFromEEPROM(OFFSET_ADDR_PAUSE);
  if (pause == 0) {
    return F("Invalid EEPROM pause duration");
  }
  uint32_t follow = readIntFromEEPROM(OFFSET_ADDR_FOLLOW);
  if (follow > 1) {
    return F("Invalid EEPROM follower setting");
  }

  // Legacy settings need only be runtime-safe, not within new-input limits.
  dot_ = dot;
  pause_ = pause;
  follower_ = follow;
  readMessageFromEEPROM();
  return nullptr;
}

void MessageStore::readMessageFromEEPROM() {
  messageLength_ = 0;
  while (messageLength_ < MESSAGE_SIZE) {
    byte b = EEPROM.read(configuration.msgBankAddr() + messageLength_);
    if (b == 0) {
      break;
    }
    message_[messageLength_++] = b;
  }
  message_[messageLength_] = 0;
}

void MessageStore::writeMessageToEEPROM() const {
  for (int i = 0; i < messageLength_; i++) {
    EEPROM.update(configuration.msgBankAddr() + i, message_[i]);
  }
  // A full-area legacy message has no terminator in EEPROM.
  if (messageLength_ < MESSAGE_SIZE) {
    EEPROM.update(configuration.msgBankAddr() + messageLength_, 0);
  }
}

void MessageStore::writeIntToEEPROM(uint16_t offset, uint32_t value) {
  uint16_t addr = configuration.msgBankAddr() + offset;
  EEPROM.update(addr, value & 0xFF);
  value >>= 8;
  EEPROM.update(addr + 1, value & 0xFF);
  value >>= 8;
  EEPROM.update(addr + 2, value & 0xFF);
  value >>= 8;
  EEPROM.update(addr + 3, value & 0xFF);
}

uint32_t MessageStore::readIntFromEEPROM(uint16_t offset) {
  uint16_t addr = configuration.msgBankAddr() + offset;
  uint32_t value = EEPROM.read(addr + 3);
  value = (value << 8) | EEPROM.read(addr + 2);
  value = (value << 8) | EEPROM.read(addr + 1);
  value = (value << 8) | EEPROM.read(addr);
  return value;
}

// The longest individual playback phase is 12 dot durations.
bool MessageStore::isSafeDotDuration(uint32_t dot) {
  return dot > 0 && dot <= UINT32_MAX / 12;
}

bool MessageStore::isValidTimingChange(uint32_t dot, uint32_t pause) {
  return isSafeDotDuration(dot) && pause <= 86400000UL && dot <= pause / 10;
}

bool MessageStore::setSpeed(uint32_t dot) {
  if (!isValidTimingChange(dot, pause_)) {
    return false;
  }
  dot_ = dot;
  writeIntToEEPROM(OFFSET_ADDR_SPEED, dot_);
  return true;
}

bool MessageStore::setPause(uint32_t pause) {
  if (!isValidTimingChange(dot_, pause)) {
    return false;
  }
  pause_ = pause;
  writeIntToEEPROM(OFFSET_ADDR_PAUSE, pause_);
  return true;
}

bool MessageStore::setFollow(uint32_t follow) {
  if (follow > 1) {
    return false;
  }
  follower_ = follow;
  writeIntToEEPROM(OFFSET_ADDR_FOLLOW, follower_);
  return true;
}

void MessageStore::beginStaging(Stage stage) {
  discardStaged();
  stage_ = stage;
}

bool MessageStore::appendStaged(const byte* data, size_t length) {
  const size_t limit = stage_ == Stage::SERIAL_INPUT ? MAX_SERIAL_LENGTH : MESSAGE_SIZE;
  if (stage_ == Stage::NONE || length > limit - stagedLength_ ||
      (length > 0 && (!data || (stagedLength_ == 0 && data[0] == NOT_SET)))) {
    discardStaged();
    return false;
  }

  for (size_t i = 0; i < length; i++) {
    if (data[i] == 0) {
      discardStaged();
      return false;
    }
  }
  if (length > 0) {
    memcpy(staging_ + stagedLength_, data, length);
    stagedLength_ += length;
  }
  staging_[stagedLength_] = 0;
  return true;
}

void MessageStore::discardStaged() {
  stage_ = Stage::NONE;
  stagedLength_ = 0;
  staging_[0] = 0;
}

bool MessageStore::commitStaged() {
  if (stage_ == Stage::NONE || (stage_ == Stage::SERIAL_INPUT && stagedLength_ == 0)) {
    return false;
  }
  messageLength_ = stagedLength_;
  memcpy(message_, staging_, messageLength_ + 1);
  writeMessageToEEPROM();
  discardStaged();
  return true;
}

void MessageStore::clearMessage() {
  discardStaged();
  messageLength_ = 0;
  message_[0] = 0;
  writeMessageToEEPROM();
}
