#pragma once
#include "Configuration.h"
#include <cassert>

// Simulate a fresh configuration object when a test fixture changes hardware roles.
inline void selectConfiguration(bool useRadio, bool transmitter, unsigned bank=0) {
  pinInputs[Configuration::PIN_DISABLE_] = useRadio ? HIGH : LOW;
  pinInputs[Configuration::PIN_XRMODE] = transmitter ? HIGH : LOW;
  pinInputs[Configuration::PIN_ID1] = bank & 1 ? LOW : HIGH;
  pinInputs[Configuration::PIN_ID2] = bank & 2 ? LOW : HIGH;
  configuration = Configuration();
  assert(configuration.begin() == nullptr);
}
