#pragma once

/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "morse.h"

extern uint32_t t_dot;
extern uint32_t t_dash;
extern uint32_t t_space;
extern uint32_t t_pause;

extern RF24 radio;

void showInstructions();

/*
 * Parse a star command, either *s<num> or *p<num>
 */
uint32_t parseIntFromLine();

void clearCommBuffer();

void previewMessage();

void transmitInteger(int tokenType, uint32_t value);

void transmitMessage();

void printLine();

uint32_t decodeInteger();

/*
 * Read a line from serial console
 * 
 * sets line_len to number of characters read
 * returns false if a top-level star command exceeds the buffer
 */
bool readLine(bool topLevel = false);

void appendLineToMessage();

void processStarCommand();

void loop_XMIT();
