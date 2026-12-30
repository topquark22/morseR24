#pragma once

#include "Encoder.h"
#include <GPIOUtils.h>

class PlaybackEngine {
public:
  enum class State : uint8_t {
    IDLE,
    PREPARE,
    MARK,
    SPACE,
    MESSAGE_PAUSE
  };

  void begin();
  bool enabled() const { return enabled_; }
  void setEnabled(bool enabled);

  // Discard this cycle without changing the permission to play again.
  void cancelCycle();
  void restartAfterPause();

  // Advance at most one timed transition. True once when a message pause ends.
  bool service();

  State state() const { return state_; }
  uint32_t intervalDuration() const;

private:
  void prepareMessage();
  void prepareNext();
  void startPhase(Encoder::Event phase, bool invalidCharacter = false);
  void armPhase(State state, uint32_t duration);
  void armInterval(uint32_t duration);

  bool enabled_ = true;
  State state_ = State::IDLE;
  Encoder encoder_;
  OneShotEvent phaseTimer_{0, false};
  uint32_t remainingDuration_ = 0;
  uint32_t dotDuration_ = 0;
  uint32_t pauseDuration_ = 0;
};

extern PlaybackEngine playbackEngine;
