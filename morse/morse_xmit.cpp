/**
 */

#include "morse.h"

bool messageChanged = false;

void loop_XMIT() {

  if (manualControl.keyPressed()) {
    manualControl.runKeyMode();
  }
 
  if (!serialConsole.available()) {
  
    if (!messageChanged && messageStore.messageLength() > 0) {
      playbackEngine.playMessage();
    }
    messageChanged = false;

  } else if (serialConsole.processInput()) {
    messageChanged = true;
  }
}