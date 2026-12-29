/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include <EEPROM.h>
#include "morse.h"

#ifdef _MORSER24_USE_PWM
#include <GPIOUtils.h>
#endif

uint32_t t_dot;
uint32_t t_dash;
uint32_t t_space;
uint32_t t_pause;

extern bool followerEnabled;

static bool logicalSignal = false;
static bool errorIndicator = false;

static bool faultActive = false;
static bool faultBlink = false;
static uint32_t faultLastChange;

byte message[MESSAGE_SIZE + 1];
int message_len;

byte commBuffer[COMM_BUFFER_SIZE];

TEXT_INTERPRETATION interpretTextAs;

RF24 radio(Configuration::PIN_CE, Configuration::PIN_CSN, Configuration::SPI_SPEED);

void clearMessage() {
  message[0] = 0;
  message_len = 0;
}

void showSettings() {
  Serial.print(F("Dot duration: "));
  Serial.print(t_dot);
  Serial.println(F(" ms"));
  Serial.print(F("Pause duration: "));
  Serial.print(t_pause);
  Serial.println(F(" ms"));
  Serial.println();
}

void prepareDevice() {
  if (NOT_SET == EEPROM.read(configuration.msgBankAddr())) {
    Serial.print(F("Initializing unused message bank "));
    Serial.println(configuration.msgBankId());
    // Validate the default speed against the default pause, not uninitialized RAM.
    t_pause = Configuration::DEFAULT_PAUSE_MS;
    setSpeed(Configuration::DEFAULT_DOT_MS);
    setPause(Configuration::DEFAULT_PAUSE_MS);
    setFollow(Configuration::DEFAULT_FOLLOWER);
    EEPROM.update(configuration.msgBankAddr(), 0);
  }
}

static void updateFollower() {
  digitalWrite(Configuration::PIN_OUT2, errorIndicator || (logicalSignal && followerEnabled));
}

void blinkRedLED(unsigned long ms) {
  digitalWrite(Configuration::PIN_RED, HIGH);
  delay(ms);
  digitalWrite(Configuration::PIN_RED, errorIndicator);
}

// Sets the red LED and other status
void setErrorIndicator(bool status) {
  errorIndicator = status;
  digitalWrite(Configuration::PIN_RED, status);
  updateFollower();
}

bool setupRadio(uint64_t deviceID, rf24_pa_dbm_e power, uint8_t channel) {

  Serial.print(F("Radio starting as device ID 0x"));
  for (int shift = 32; shift >= 0; shift -= 8) {
    byte octet = (deviceID >> shift) & 0xFF;
    if (octet < 0x10) {
      Serial.print('0');
    }
    Serial.print(octet, HEX);
  }
  Serial.println();

 // power 0=RF24_PA_MIN, 1=RF24_PA_LOW, 2=RF24_PA_HIGH, 3=RF24_PA_MAX

  Serial.print(F("Power set to ")); Serial.println(power);

  Serial.print(F("Channel set to "));
  Serial.println(channel);

  if (!radio.begin()) {
    enterFault(F("Radio initialization failed; check radio connection"));
    return false;
  }

  if (!radio.isChipConnected()) {
    enterFault(F("Radio not connected"));
    return false;
  }

  // Data rate: Can set to RF24_1MBPS, RF24_2MBPS, RF24_250KBPS (nRF24L01+ only)
  if (!radio.setDataRate(RF24_1MBPS)) {
    enterFault(F("Radio data rate configuration failed"));
    return false;
  }
  
  radio.setPALevel(power);
  radio.setChannel(channel);

  // The radio link is one-way; disable hardware acknowledgments and retries.
  radio.setAutoAck(false);
  radio.setRetries(0, 0);

  if (configuration.transmitMode()) {
    radio.openWritingPipe(deviceID); // Get NRF24L01 ready to transmit
    radio.stopListening();
  } else { // recv mode
    radio.openReadingPipe(1, deviceID); // Get NRF24L01 ready to receive
    radio.startListening(); // Listen to see if information received
  }

  // visual indication that radio has started:
  // single blink for transmitter (master), double blink for receiver (slave)
  blinkRedLED(100);
  if (!configuration.transmitMode()) {
    delay(100);
    blinkRedLED(100);
  }
  return true;
}

void writeMessageToEEPROM() {
  if (message_len < 0 || message_len > MESSAGE_SIZE) {
    Serial.println(F("Invalid message length for EEPROM save"));
    return;
  }
  for (int i = 0; i < message_len; i++) {
    EEPROM.update(configuration.msgBankAddr() + i, message[i]);
  }
  // A full-area legacy message has no terminator in EEPROM.
  if (message_len < MESSAGE_SIZE) {
    EEPROM.update(configuration.msgBankAddr() + message_len, 0);
  }
}

void printMessage() {
  for (int i = 0; i < message_len; i++) {
    Serial.print((char)message[i]);
    if ((i + 1) % (CONSOLE_WIDTH - 1) == 0) {
      Serial.println();
    }
  }
}

void readMessageFromEEPROM() {
  message_len = 0;
  while (message_len < MESSAGE_SIZE) {
    byte b = EEPROM.read(configuration.msgBankAddr() + message_len);
    if (b == 0) {
      break;
    }
    message[message_len++] = b;
  }
  message[message_len] = 0;
}

void writeIntToEEPROM(uint16_t addr, uint32_t value) {
  EEPROM.update(addr, value & 0xFF);
  value >>= 8;
  EEPROM.update(addr + 1, value & 0xFF);
  value >>= 8;
  EEPROM.update(addr + 2, value & 0xFF);
  value >>= 8;
  EEPROM.update(addr + 3, value & 0xFF);
}

uint32_t readIntFromEEPROM(uint16_t addr) {
  uint32_t value = EEPROM.read(addr + 3);
  value = (value << 8) | EEPROM.read(addr + 2);
  value = (value << 8) | EEPROM.read(addr + 1);
  value = (value << 8) | EEPROM.read(addr);
  return value;
}
void writeSpeedToEEPROM() {
  writeIntToEEPROM(configuration.msgBankAddr() + OFFSET_ADDR_SPEED, t_dot);
}

// The longest individual playback phase is 12 dot durations.
static bool isSafeDotDuration(uint32_t dot) {
  return dot > 0 && dot <= UINT32_MAX / 12;
}

static bool isValidTimingChange(uint32_t dot, uint32_t pause) {
  return isSafeDotDuration(dot) && pause <= 86400000UL && dot <= pause / 10;
}

bool readSpeedFromEEPROM() {
  uint32_t dot = readIntFromEEPROM(configuration.msgBankAddr() + OFFSET_ADDR_SPEED);
  if (!isSafeDotDuration(dot)) {
    enterFault(F("Invalid EEPROM dot duration"));
    return false;
  }
  t_dot = dot;
  t_dash = 3 * t_dot;
  t_space = 6 * t_dot;
  return true;
}

void writePauseToEEPROM() {
  writeIntToEEPROM(configuration.msgBankAddr() + OFFSET_ADDR_PAUSE, t_pause);
}

bool readPauseFromEEPROM() {
  uint32_t pause = readIntFromEEPROM(configuration.msgBankAddr() + OFFSET_ADDR_PAUSE);
  if (pause == 0) {
    enterFault(F("Invalid EEPROM pause duration"));
    return false;
  }
  t_pause = pause;
  return true;
}

void writeFollowToEEPROM() {
  writeIntToEEPROM(configuration.msgBankAddr() + OFFSET_ADDR_FOLLOW, followerEnabled);
}

bool readFollowFromEEPROM() {
  uint32_t follow = readIntFromEEPROM(configuration.msgBankAddr() + OFFSET_ADDR_FOLLOW);
  if (follow > 1) {
    enterFault(F("Invalid EEPROM follower setting"));
    return false;
  }
  followerEnabled = follow;
  updateFollower();
  return true;
}

void enterFault(const __FlashStringHelper* cause, bool blink) {
  if (faultActive) {
    return;
  }
  faultActive = true;
  faultBlink = blink;
  enableDisplay(false);
  setOutput(false);
  setErrorIndicator(true);
  faultLastChange = millis();
  Serial.print(F("FAULT: "));
  Serial.println(cause);
}

bool serviceFault() {
  if (faultActive && faultBlink) {
    uint32_t now = millis();
    if (now - faultLastChange >= 250) {
      setErrorIndicator(!errorIndicator);
      faultLastChange = now;
    }
  }
  return faultActive;
}

#ifdef _MORSER24_USE_PWM
static Dejitter pwmInput(Configuration::PIN_PWM, 2, 2);

void initPWM() {
  pwmInput.begin();
}

int getPWM() {
  return adcToU8(pwmInput.read());
}
#endif

void setOutput(bool value) {
  if (faultActive) {
    value = false;
  }
  logicalSignal = value;
  if (value) {
    digitalWrite(Configuration::PIN_OUT_, LOW);
  }
#ifdef _MORSER24_USE_PWM
  analogWrite(Configuration::PIN_OUT, value ? getPWM() : 0);
#else
  digitalWrite(Configuration::PIN_OUT, value);
#endif
  if (!value) {
    digitalWrite(Configuration::PIN_OUT_, HIGH);
  }
  updateFollower();
}

bool buttonPressed() {
  return !digitalRead(Configuration::PIN_BUTTON_);
}

void beep(uint32_t beep_ms) {
  setOutput(1);
  delay(beep_ms);
  setOutput(0);
  delay(t_dot);
}

void dot() {
  beep(t_dot);
}

void dash() {
  beep(t_dash);
}

static bool isValidUnary(char c) {
  c = toUpperCase(c);
  return ' ' == c || ('0' <= c && c <= '9');
}

static bool isValidHex(char c) {
  c = toUpperCase(c);
  return isValidUnary(c) || ('A' <= c && c <= 'F');
}

static bool isValidMorse(char c) {
  c = toUpperCase(c);
  return isValidUnary(c) || ('A' <= c && c <= 'Z') || '.' == c || ',' == c || '?' == c || '/' == c || '@' == c;
}

static bool isValidChess(char c) {
  c = toLowerCase(c);
  return ' ' == c || ('a' <= c && c <= 'h') || ('1' <= c && c <= '8');
}

void indicateInvalidChar() {
  Serial.print(F("*"));
  blinkRedLED(t_dot);
  delay(2 * t_dot);
}

void displayMorse(char c, bool& wordGapEligible) {
  if (' ' == c) {
    // Extend a preceding Morse character's 3T gap to 7T only once.
    delay((wordGapEligible ? 4 : 7) * t_dot);
    wordGapEligible = false;
    return;
  }
  wordGapEligible = isValidMorse(c);
  if (!wordGapEligible) {
    indicateInvalidChar();
  } else {
    c = toUpperCase(c);
    switch (c) {
      case 'A' :
        dot(); dash();
        break;
      case 'B' :
        dash(); dot(); dot(); dot();
        break;
      case 'C' :
        dash(); dot(); dash(); dot();
        break;
      case 'D' :
        dash(); dot(); dot();
        break;
      case 'E' :
        dot();
        break;
      case 'F' :
        dot(); dot(); dash(); dot();
        break;
      case 'G' :
        dash(); dash(); dot();
        break;
      case 'H' :
        dot(); dot(); dot(); dot();
        break;
      case 'I' :
        dot(); dot();
        break;
      case 'J' :
        dot(); dash(); dash(); dash();
        break;
      case 'K' :
        dash(); dot(); dash();
        break;
      case 'L' :
        dot(); dash(); dot(); dot();
        break;
      case 'M' :
        dash(); dash();
        break;
      case 'N' :
        dash(); dot();
        break;
      case 'O' :
        dash(); dash(); dash();
        break;
      case 'P' :
        dot(); dash(); dash(); dot();
        break;
      case 'Q' :
        dash(); dash(); dot(); dash();
        break;
      case 'R' :
        dot(); dash(); dot();
        break;
      case 'S' :
        dot(); dot(); dot();
        break;
      case 'T' :
        dash();
        break;
      case 'U' :
        dot(); dot(); dash();
        break;
      case 'V' :
        dot(); dot(); dot(); dash();
        break;
      case 'W' :
        dot(); dash(); dash();
        break;
      case 'X' :
        dash(); dot(); dot(); dash();
        break;
      case 'Y' :
        dash(); dot(); dash(); dash();
        break;
      case 'Z' :
        dash(); dash(); dot(); dot();
        break;
      case '0' :
        dash(); dash(); dash(); dash(); dash();
        break;
      case '1' :
        dot(); dash(); dash(); dash(); dash();
        break;
      case '2' :
        dot(); dot(); dash(); dash(); dash();
        break;
      case '3' :
        dot(); dot(); dot(); dash(); dash();
        break;
      case '4' :
        dot(); dot(); dot(); dot(); dash();
        break;
      case '5' :
        dot(); dot(); dot(); dot(); dot();
        break;
      case '6' :
        dash(); dot(); dot(); dot(); dot();
        break;
      case '7' :
        dash(); dash(); dot(); dot(); dot();
        break;
      case '8' :
        dash(); dash(); dash(); dot(); dot();
        break;
      case '9' :
        dash(); dash(); dash(); dash(); dot();
        break;
      case '.' :
        dot(); dash(); dot(); dash(); dot(); dash();
        break;
      case ',' :
        dash(); dash(); dot(); dot(); dash(); dash();
        break;
      case '?' :
        dot(); dot(); dash(); dash(); dot(); dot();
        break;
      case '/' :
        dash(); dot(); dot(); dash(); dot();
        break;
      case '@' :
        dot(); dash(); dash(); dot(); dash(); dot();
        break;
    }
  }
  delay(2 * t_dot); // inter-character break is 3 including 1 from last dot/dash
}

int ascToHex(char c) {
  char C = toUpperCase(c);
  int n;
  if ('A' <= C && C <= 'F') {
    n = C - 'A' + 0xA;
  } else if ('0' <= c && c <= '9') {
    n = C - '0';
  } else {
    Serial.print(F("Invalid nybble ")); Serial.print(c);
    return -1;
  }
  return n;
}

void displayHex(char c) {
  if (!isValidHex(c)) {
    indicateInvalidChar();
  } else {
    if (' ' == c) {
      delay(t_space);
      return;
    }
    int n = ascToHex(c);
    if (n < 0) {
      Serial.print(F("Invalid nybble ")); Serial.print(c);
      return;
    }
    for (int i = 3; i >= 0; i--) {
      n & (1 << i) ? dash() : dot();
    }
  }
  delay(t_space);
}

/**
   Transmit a number in unary
     - Zero represented by a single dash
     - Number n represented by n dots
     - Recommend keeping 0 <= n <= 9
*/
void displayUnary(char c) {
  if (!isValidUnary(c)) {
    indicateInvalidChar();
  } else {
    if (' ' == c) {
      delay(t_space);
      return;
    }
    int n = ascToHex(c);
    if (n < 0) {
      Serial.print(F("Invalid digit "));
      Serial.print(c);
      return;
    }
    if (n == 0) {
      dash();
    } else {
      for (int i = 0; i < n; i++) {
        dot();
      }
    }
  }
  delay(2 * t_dot);
}

/**
   display chess coordinates 'A'-'H', '1'-'8' as unary 1-8
*/
void displayChess(char c) {
  if (!isValidChess(c)) {
    indicateInvalidChar();
  } else {
    if (' ' == c) {
      delay(2 * t_space);
      return;
    }
    char C = toUpperCase(c);
    int n;
    uint32_t dly;
    if ('A' <= C && C <= 'H') {
      n = C - 'A' + 1;
      dly = 3 * t_dot;
    } else if ('1' <= C && C <= '8') {
      n = C - '0';
      dly = t_space;
    } else {
      Serial.print(F("Invalid digit ")); Serial.print(c);
      return;
    }
    for (int i = 0; i < n; i++) {
      dot();
    }
    delay(dly);
  }
}

bool displayEnabled = true;

void enableDisplay(bool enable) {
  displayEnabled = enable;
}

void displayMessage() {
  if (!displayEnabled || 0 == message_len) {
    return;
  }
  if (logicalSignal) {
    setOutput(false);
  }
  interpretTextAs = MORSE;
  bool wordGapEligible = false;
  int i;
  char c = message[0];
  for (i = 0; c != 0 && i < message_len; c = message[++i]) {

    if (buttonPressed()) {
        Serial.println(F("-- Entering test mode"));
        testRoutine(); // never returns
    }

    if (!configuration.transmitMode()) {
      // recv mode
      if (configuration.radioEnabled() && radio.available()) {
        // abort display when new message comes in
        break;
      }
    } else if (Serial.available()) {
      // abort display to allow entry of new message
      break;
    }

    Serial.print(c);
    if (SW_HEXADECIMAL == c) {
      interpretTextAs = HEXADECIMAL;
      continue;
    } else if (SW_UNARY == c) {
      interpretTextAs = UNARY;
      continue;
    } else if (SW_CHESS == c) {
      interpretTextAs = CHESS;
      continue;
    } else if ('_' == c) {
      interpretTextAs = MORSE;
      continue;
    }
 
    if (interpretTextAs != MORSE) {
      wordGapEligible = false;
    }
    switch (interpretTextAs) {
    case MORSE:
      displayMorse(c, wordGapEligible);
      break;
    case HEXADECIMAL:
      displayHex(c);
      break;
    case UNARY:
      displayUnary(c);
      break;
    case CHESS:
      displayChess(c);
      break;
    }
    if ((i + 1) % (CONSOLE_WIDTH - 1) == 0) {
      Serial.println();
    }
  }
  Serial.println();
  delay(t_pause);
};

/*
   Sets the duration of 1 dot in ms
*/
bool setSpeed(uint32_t t_dot_ms) {
  if (!isValidTimingChange(t_dot_ms, t_pause)) {
    Serial.println(F("Invalid speed"));
    return false;
  }
  t_dot = t_dot_ms;
  t_dash = 3 * t_dot;
  t_space = 6 * t_dot;
  writeSpeedToEEPROM();
  Serial.print(F("-- speed set to "));
  Serial.println(t_dot);
  return true;
}

bool setPause(uint32_t t_pause_ms) {
  if (!isValidTimingChange(t_dot, t_pause_ms)) {
    Serial.println(F("Invalid pause"));
    return false;
  }
  t_pause = t_pause_ms;
  writePauseToEEPROM();
  Serial.print(F("-- pause set to "));
  Serial.println(t_pause);
  return true;
}

void setFollow(bool follow) {
  followerEnabled = follow;
  updateFollower();
  writeFollowToEEPROM();
}

void testRoutine() {
  Serial.println(F("Manual mode"));
  int prevValue = -1;
  while (1) {
    int value = buttonPressed();
    if (value != prevValue) {
      prevValue = value;
      setOutput(value);
      if (configuration.transmitMode()) {
        transmitInteger(TOKEN_MANUAL, value);
      }
    }
    delay(10);
    if (Serial.available()) {
      Serial.println(F("Exiting manual mode"));
      return;
    }
  }
}
