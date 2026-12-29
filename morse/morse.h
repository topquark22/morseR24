#pragma once

/**
 * General includes
*/

#include <Arduino.h>

#include "morse_xmit.h"
#include "morse_recv.h"

#include "Configuration.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "ManualControl.h"
#include "PlaybackEngine.h"
#include "SerialConsole.h"
#include "RadioTransport.h"

void enterFault(const __FlashStringHelper* cause, bool blink = true);

/*
   Sets the duration of 1 dot in ms
*/
bool setSpeed(uint32_t t_dot_ms);

bool setPause(uint32_t t_pause_ms);

bool setFollow(uint32_t follow);
