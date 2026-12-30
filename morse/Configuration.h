#pragma once

#include <Arduino.h>

// radio channel (allow to override at compile time)
#ifndef MORSER24_RADIO_CHANNEL_BASE
  #define MORSER24_RADIO_CHANNEL_BASE 40
#endif

// Device ID setting (allow to override at compile time)
#ifndef MORSER24_DEVICE_ID
  #define MORSER24_DEVICE_ID 0x600DFF2440LL
#endif

// Detect boards having support for analog input on A6, A7
#if NUM_ANALOG_INPUTS >= 8 && !defined(MORSER24_NO_PWM)
  #define _MORSER24_USE_PWM
#endif

#ifdef _MORSER24_USE_PWM
  #warning Compiled with PWM support
#else
  #warning Compiled without PWM support
#endif

class Configuration {
public:
  enum class Role : uint8_t {
    INVALID,
    STANDALONE,
    MASTER,
    SLAVE
  };

  static constexpr uint8_t PIN_DISABLE_ = 4; // wire to GND if not using radio

  static constexpr uint8_t PIN_BUTTON_ = 6; // code key switch for manual input in test mode

  static constexpr uint8_t PIN_OUT = 5; // output
  static constexpr uint8_t PIN_OUT_ = 3; // inverted output

  static constexpr uint8_t PIN_RED = 2; // LED, hemorrhoid condition

  // the recommended integrated boards
  static constexpr uint8_t PIN_CE = 10;
  static constexpr uint8_t PIN_CSN = 9;
  static constexpr uint8_t PIN_OUT2 = 7; // secondary output
  static constexpr uint8_t PIN_XRMODE = 8; // wire to GND for recv (slave) mode; else xmit (master) mode

  // radio output power = 2*A0 + A1
  static constexpr uint8_t PIN_PWR2 = A0;
  static constexpr uint8_t PIN_PWR1 = A1;

  // Which RF channel to communicate on, 0-125
  // default 70 = 40 + 10 + 20
  static constexpr int64_t CHANNEL_BASE = MORSER24_RADIO_CHANNEL_BASE;
  static constexpr uint8_t PIN_CH10 = A2; // if not wired low, add 10 to CHANNEL_BASE
  static constexpr uint8_t PIN_CH20 = A3; // if not wired low, add 20 to CHANNEL_BASE

  static constexpr uint64_t DEVICE_ID_BASE = MORSER24_DEVICE_ID;
  static constexpr uint8_t PIN_ID2 = A4; // if wired low, add 0x2 to ID_BASE
  static constexpr uint8_t PIN_ID1 = A5; // if wired low, add 0x1 to ID_BASE

#ifdef _MORSER24_USE_PWM
  // analog input for PWM duty cycle. In most cases you would wire this HIGH
  // (it's right next to the +5V pin), or else connect to a POT/voltage divider.
  static constexpr uint8_t PIN_PWM = A7;
#endif

  // defaults
  static constexpr uint32_t DEFAULT_DOT_MS = 100;
  static constexpr uint32_t DEFAULT_PAUSE_MS = 3000;
  static constexpr bool DEFAULT_FOLLOWER = false;

  static constexpr int BAUD_RATE = 9600;
  static constexpr uint32_t SPI_SPEED = 8000000;
  static constexpr uint16_t MSG_BANK_SIZE = 0x100;

  // Sample the configuration jumpers at reset. Return a fault cause, or nullptr.
  const __FlashStringHelper* begin();

  Role role() const { return role_; }
  bool radioEnabled() const { return role_ == Role::MASTER || role_ == Role::SLAVE; }
  bool transmitMode() const { return role_ == Role::MASTER || role_ == Role::STANDALONE; }
  uint8_t msgBankId() const { return msgBankId_; }
  uint16_t msgBankAddr() const { return MSG_BANK_SIZE * msgBankId_; }
  uint8_t channel() const { return channel_; }
  uint8_t power() const { return power_; }
  uint64_t deviceID() const { return DEVICE_ID_BASE + msgBankId_; }

private:
  Role role_ = Role::INVALID;
  uint8_t msgBankId_ = 0;
  uint8_t channel_ = 0;
  uint8_t power_ = 0;
};

extern Configuration configuration;
