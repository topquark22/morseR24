#include "PlaybackEngine.h"
#include "morse.h"
#include "Encoder.h"

PlaybackEngine playbackEngine;

void PlaybackEngine::prepareResume() {
  outputController.setOutput(LOW); // in case of previous ^1 command
  delay(messageStore.spaceDuration()); // in case of previous ^1 command
}

void PlaybackEngine::playMessage() {
  if (!enabled_ || 0 == messageStore.messageLength()) {
    return;
  }
  if (outputController.logicalSignal()) {
    outputController.setOutput(false);
  }
  Encoder encoder;
  encoder.begin(messageStore.message(), messageStore.messageLength());
  const uint32_t dotDuration = messageStore.dotDuration();
  while (encoder.hasNextCharacter()) {

    if (manualControl.keyPressed()) {
      serialConsole.println(F("-- Entering test mode"));
      manualControl.runKeyMode();
    }

    if (!configuration.transmitMode()) {
      // recv mode
      if (configuration.radioEnabled() && radioPlaybackInterrupted()) {
        // abort display when new message comes in
        break;
      }
    } else if (serialConsole.playbackInterrupted()) {
      // abort display to allow entry of new message
      break;
    }

    Encoder::Event character = encoder.next();
    serialConsole.print((char)character.value);
    if (character.kind == Encoder::Kind::MODE_SWITCH) {
      continue;
    }

    bool invalidCharacter = character.kind == Encoder::Kind::INVALID_CHARACTER;
    if (invalidCharacter) {
      serialConsole.print(F("*"));
    }
    while (!encoder.atCharacterBoundary()) {
      Encoder::Event phase = encoder.next();
      uint32_t duration = phase.value * dotDuration;
      if (phase.kind == Encoder::Kind::MARK) {
        outputController.setOutput(true);
        delay(duration);
        outputController.setOutput(false);
      } else {
        if (invalidCharacter) {
          // The blocking diagnostic blink is the first T of the encoded silence.
          outputController.blinkRedLED(dotDuration);
          duration -= dotDuration;
          invalidCharacter = false;
        }
        delay(duration);
      }
    }
    if (encoder.offset() % (SerialConsole::CONSOLE_WIDTH - 1) == 0) {
      serialConsole.println();
    }
  }
  serialConsole.println();
  delay(messageStore.pauseDuration());
}
