#pragma once

#include <Arduino.h>
#include <RF24.h>

class RadioTransport {
public:
  // Legacy packet tokens (first byte of every 32-byte frame).
  static constexpr int TOKEN_MANUAL = 1;
  static constexpr int TOKEN_SPEED = 2;
  static constexpr int TOKEN_PAUSE = 3;
  static constexpr int TOKEN_MESSAGE = 4;
  static constexpr int TOKEN_FOLLOWER = 5;

  RadioTransport();

  // Configure the radio using the reset-latched configuration.
  // Return a specific fault cause, or nullptr on success.
  const __FlashStringHelper* begin();

  void transmitInteger(int tokenType, uint32_t value);
  void transmitMessage();

  // A successful available() permits peeking or taking the next packet.
  // Peek retains it in the existing buffer; take releases the pending flag.
  bool available();
  uint8_t peekPacketType();
  uint8_t takePacket();

  // Decode the packet most recently taken, before another packet is read.
  uint32_t decodeInteger() const;

  // The initial message packet has already been taken. Assemble into the
  // shared MessageStore staging area and commit only on successful reception.
  bool receiveMessage();

private:
  static constexpr int COMM_BUFFER_SIZE = 32;
  static constexpr int CHUNK_SIZE = COMM_BUFFER_SIZE - 1;
  static constexpr int MAX_RECV_TIME = 1000;

  void clearCommBuffer(int tokenType);
  bool writeRadioPacket();
  int decodeCommBuffer();

  RF24 radio_;
  byte commBuffer_[COMM_BUFFER_SIZE] = {0};
  bool packetPending_ = false;
};

extern RadioTransport radioTransport;
