#include "PlaybackEngine.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "SerialConsole.h"

PlaybackEngine playbackEngine;

void PlaybackEngine::begin() {
  phaseTimer_.begin();
  setEnabled(true);
}

void PlaybackEngine::cancelCycle() {
  phaseTimer_.reset();
  remainingDuration_ = 0;
  if (state_ != State::IDLE) {
    if (outputController.logicalSignal()) {
      outputController.setOutput(false);
    }
    outputController.cancelInvalidBlink();
    if (state_ != State::MESSAGE_PAUSE && encoder_.offset() > 0) {
      serialConsole.playbackNewline();
    }
  }
  state_ = State::IDLE;
  encoder_.begin(nullptr, 0);
}

void PlaybackEngine::setEnabled(bool enabled) {
  cancelCycle();
  enabled_ = enabled;
}

void PlaybackEngine::prepareMessage() {
  encoder_.begin(messageStore.message(), messageStore.messageLength());
  dotDuration_ = messageStore.dotDuration();
  pauseDuration_ = messageStore.pauseDuration();
  state_ = State::PREPARE;
}

void PlaybackEngine::restartAfterPause() {
  setEnabled(true);
  if (outputController.logicalSignal()) {
    outputController.setOutput(false);
  }
  if (messageStore.messageLength() > 0) {
    prepareMessage();
    armPhase(State::MESSAGE_PAUSE, pauseDuration_);
  }
}

uint32_t PlaybackEngine::intervalDuration() const {
  return phaseTimer_.is_active() ? phaseTimer_.pulse_ms() : 0;
}

void PlaybackEngine::armInterval(uint32_t duration) {
  // Split exceptionally long legacy intervals so that rollover cannot hide
  // their expiry between normal service calls. Do not change the signal.
  const uint32_t limit = UINT32_MAX / 2;
  const uint32_t interval = duration > limit ? limit : duration;
  remainingDuration_ = duration - interval;
  phaseTimer_.set_pulse_ms(interval);
  phaseTimer_.trigger();
}

void PlaybackEngine::armPhase(State state, uint32_t duration) {
  state_ = state;
  armInterval(duration);
}

void PlaybackEngine::startPhase(Encoder::Event phase, bool invalidCharacter) {
  const bool mark = phase.kind == Encoder::Kind::MARK;
  if (outputController.logicalSignal() != mark) {
    outputController.setOutput(mark);
  }
  if (invalidCharacter) {
    outputController.startInvalidBlink(dotDuration_);
  }
  armPhase(mark ? State::MARK : State::SPACE, phase.value * dotDuration_);
}

void PlaybackEngine::prepareNext() {
  if (!encoder_.atCharacterBoundary()) {
    startPhase(encoder_.next());
    return;
  }
  if (!encoder_.hasNextCharacter()) {
    serialConsole.playbackNewline();
    armPhase(State::MESSAGE_PAUSE, pauseDuration_);
    return;
  }

  Encoder::Event character = encoder_.next();
  const bool invalid = character.kind == Encoder::Kind::INVALID_CHARACTER;
  serialConsole.playbackCharacter((char)character.value, invalid);
  if (character.kind != Encoder::Kind::MODE_SWITCH) {
    startPhase(encoder_.next(), invalid);
  }
}

bool PlaybackEngine::service() {
  if (!enabled_) {
    return false;
  }
  if (state_ == State::IDLE) {
    if (messageStore.messageLength() == 0) {
      return false;
    }
    if (outputController.logicalSignal()) {
      outputController.setOutput(false);
    }
    prepareMessage();
  }

  if (state_ == State::PREPARE) {
    prepareNext();
    return false;
  }
  if (phaseTimer_.read()) {
    return false;
  }
  if (remainingDuration_ > 0) {
    armInterval(remainingDuration_);
    return false;
  }

  if (state_ == State::MESSAGE_PAUSE) {
    prepareMessage();
    return true;
  }
  if (state_ == State::MARK) {
    // Deassert immediately, before preparing the following space.
    outputController.setOutput(false);
  } else if (encoder_.atCharacterBoundary() &&
             encoder_.offset() % (SerialConsole::CONSOLE_WIDTH - 1) == 0) {
    serialConsole.playbackNewline();
  }
  state_ = State::PREPARE;
  prepareNext();
  return false;
}
