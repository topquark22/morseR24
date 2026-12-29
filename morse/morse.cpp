/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "morse.h"

void enterFault(const __FlashStringHelper* cause, bool blink) {
  if (outputController.faultActive()) {
    return;
  }
  playbackEngine.setEnabled(false);
  outputController.latchFault(blink);
  serialConsole.print(F("FAULT: "));
  serialConsole.println(cause);
}

/*
   Sets the duration of 1 dot in ms
*/
bool setSpeed(uint32_t t_dot_ms) {
  if (!messageStore.setSpeed(t_dot_ms)) {
    serialConsole.println(F("Invalid speed"));
    return false;
  }
  serialConsole.print(F("-- speed set to "));
  serialConsole.println(messageStore.dotDuration());
  return true;
}

bool setPause(uint32_t t_pause_ms) {
  if (!messageStore.setPause(t_pause_ms)) {
    serialConsole.println(F("Invalid pause"));
    return false;
  }
  serialConsole.print(F("-- pause set to "));
  serialConsole.println(messageStore.pauseDuration());
  return true;
}

bool setFollow(uint32_t follow) {
  if (follow > 1) {
    return false;
  }
  // Apply the accepted output change before the synchronous EEPROM write.
  outputController.setFollower(follow != 0);
  return messageStore.setFollow(follow);
}
