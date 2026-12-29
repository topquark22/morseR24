#pragma once

/**
 * General includes
*/

#include <Arduino.h>
#include <RF24_config.h>
#include <nRF24L01.h>
#include <RF24.h>

#include "morse_xmit.h"
#include "morse_recv.h"

#include "Configuration.h"
#include "MessageStore.h"

// packet type tokens (first byte of commBuffer)
const int TOKEN_MANUAL = 1;
const int TOKEN_SPEED = 2;
const int TOKEN_PAUSE = 3;
const int TOKEN_MESSAGE = 4;
const int TOKEN_FOLLOWER = 5;

// commBuffer[] is used to store/receive message via radio
// Format:
//   commBuffer[0] : token indicating message type (1 byte)
//   commBuffer[1] to commBuffer[31]: data block
const int COMM_BUFFER_SIZE = 32;
const int CHUNK_SIZE = COMM_BUFFER_SIZE - 1;

/**
   Text interpretation (can using special character mid-message)
*/
enum TEXT_INTERPRETATION {
  MORSE, // '_' in stream
  HEXADECIMAL,  // '$' in stream
  UNARY, // '#' in stream
  CHESS  // '%' in stream
};

const char SW_MORSE = '_';
const char SW_HEXADECIMAL  = '$';
const char SW_UNARY = '#';
const char SW_CHESS = '%';

// Width of serial console
const int CONSOLE_WIDTH = 80;

void blinkRedLED(unsigned long ms);

void showSettings();

bool setupRadio(uint64_t deviceID, rf24_pa_dbm_e power, uint8_t channel);

#ifdef _MORSER24_USE_PWM
void initPWM();
int getPWM();
#endif

void setOutput(bool value);

void enterFault(const __FlashStringHelper* cause, bool blink = true);

bool serviceFault();

void enableDisplay(bool enabled);

void displayMessage();

bool buttonPressed();

void testRoutine();

// Sets the red LED and other status
void setErrorIndicator(bool status);

/*
   Sets the duration of 1 dot in ms
*/
bool setSpeed(uint32_t t_dot_ms);

bool setPause(uint32_t t_pause_ms);

bool setFollow(uint32_t follow);

/*
 * Append commBuffer bytes to message buffer
 * @return number of bytes appended, or -1 for an invalid packet
 */
int decodeCommBuffer();

void testRoutine();
