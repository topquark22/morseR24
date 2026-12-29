/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "morse.h"
#include "morse_recv.h"

static void receiveFollower() {
  if (!setFollow(radioTransport.decodeInteger())) {
    serialConsole.println(F("Invalid follower packet value"));
    outputController.setErrorIndicator(true);
  }
}

bool radioPlaybackInterrupted() {
  while (radioTransport.available()) {
    if (radioTransport.peekPacketType() != RadioTransport::TOKEN_FOLLOWER) {
      return true;
    }
    radioTransport.takePacket();
    outputController.setErrorIndicator(false);
    receiveFollower();
  }
  return false;
}

void loop_RECV() {
  if (radioTransport.available()) {
    outputController.setErrorIndicator(false);
    switch (radioTransport.takePacket()) {
      case RadioTransport::TOKEN_MESSAGE: {
        outputController.setOutput(false);
        playbackEngine.setEnabled(false);
        if (radioTransport.receiveMessage()) {
          playbackEngine.setEnabled(true);
        } else {
          outputController.setErrorIndicator(true);
        }
        break;
      }
      case RadioTransport::TOKEN_MANUAL: { // special case manual transmission
        uint32_t value = radioTransport.decodeInteger();
        if (value > 1) {
          serialConsole.println(F("Invalid manual packet value"));
          outputController.setErrorIndicator(true);
          break;
        }
        playbackEngine.setEnabled(false);
        manualControl.setRemoteState(value);
        break;
      }
      case RadioTransport::TOKEN_SPEED: { // speed was transmitted
        if (!setSpeed(radioTransport.decodeInteger())) {
          outputController.setErrorIndicator(true);
        }
        break;
      }
      case RadioTransport::TOKEN_PAUSE: { // pause was transmitted
        if (!setPause(radioTransport.decodeInteger())) {
          outputController.setErrorIndicator(true);
        }
        break;
      }
      case RadioTransport::TOKEN_FOLLOWER: { // follower control command received
        receiveFollower();
        break;
      }
      default: { // invalid packet token
        serialConsole.println(F("Invalid packet received"));
        outputController.setErrorIndicator(true);
      }
    }
  }
  playbackEngine.playMessage();
}