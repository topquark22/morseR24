#pragma once

#include "Configuration.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "PlaybackEngine.h"
#include <cassert>

// Observe the actual pin levels during a simulated interval. The firmware's
// delay() log remains separate, so tests can reject blocking playback.
inline void advancePlaybackClock(uint32_t ms) {
  if (ms) {
    phases.emplace_back(pinWrites[Configuration::PIN_OUT_] == LOW,
                        pinWrites[Configuration::PIN_RED] == HIGH, ms);
    mockMillis += ms;
  }
}

inline void advancePlaybackInterval() {
  const uint32_t interval = playbackEngine.intervalDuration();
  const uint32_t dot = messageStore.dotDuration();
  if (pinWrites[Configuration::PIN_RED] == HIGH && interval >= dot) {
    // Service the independent invalid-character indicator at its own deadline.
    advancePlaybackClock(dot);
    outputController.serviceStatus();
    advancePlaybackClock(interval - dot);
  } else {
    advancePlaybackClock(interval);
  }
}

inline void collectPlaybackCycle() {
  for (unsigned calls = 0; calls < 20000; ++calls) {
    outputController.serviceStatus();
    if (playbackEngine.service()) return;
    if (playbackEngine.state() == PlaybackEngine::State::IDLE) return;
    advancePlaybackInterval();
  }
  assert(false && "playback failed to complete one bounded cycle");
}
