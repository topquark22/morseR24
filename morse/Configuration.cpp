#include "Configuration.h"

Configuration configuration;

const __FlashStringHelper* Configuration::begin() {
  // Configuration is fixed until reset.
  if (role_ != Role::INVALID) {
    return nullptr;
  }

  // configuration jumpers
  pinMode(PIN_DISABLE_, INPUT_PULLUP);
  pinMode(PIN_XRMODE, INPUT_PULLUP);
  pinMode(PIN_ID1, INPUT_PULLUP);
  pinMode(PIN_ID2, INPUT_PULLUP);
  pinMode(PIN_CH10, INPUT_PULLUP);
  pinMode(PIN_CH20, INPUT_PULLUP);
  pinMode(PIN_PWR2, INPUT_PULLUP);
  pinMode(PIN_PWR1, INPUT_PULLUP);

  const bool useRadio = digitalRead(PIN_DISABLE_);
  const bool transmit = digitalRead(PIN_XRMODE);

  if (!useRadio && !transmit) {
    return F("Unsupported configuration: slave mode with radio disabled");
  }

  msgBankId_ = 2 * !digitalRead(PIN_ID2) + !digitalRead(PIN_ID1);

  channel_ = 0;
  power_ = 0;
  if (useRadio) {
    if (CHANNEL_BASE < 0 || CHANNEL_BASE > 125) {
      return F("Invalid radio channel base");
    }
    int channel = (int) CHANNEL_BASE + 10 * digitalRead(PIN_CH10) + 20 * digitalRead(PIN_CH20);
    if (channel > 125) {
      return F("Invalid radio channel");
    }
    if (DEVICE_ID_BASE > 0xFFFFFFFFFFULL - msgBankId_) {
      return F("Invalid radio device ID");
    }
    channel_ = channel;
    power_ = 2 * digitalRead(PIN_PWR2) + digitalRead(PIN_PWR1);
  }

  if (useRadio) {
    role_ = transmit ? Role::MASTER : Role::SLAVE;
  } else {
    role_ = Role::STANDALONE;
  }
  return nullptr;
}
