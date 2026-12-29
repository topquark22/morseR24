#pragma once

/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "morse.h"

extern RF24 radio;

void clearCommBuffer();

void transmitInteger(int tokenType, uint32_t value);

void transmitMessage();

uint32_t decodeInteger();

void loop_XMIT();
