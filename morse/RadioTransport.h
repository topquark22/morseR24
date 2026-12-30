#pragma once

#include <Arduino.h>
#include <RF24.h>
#include <GPIOUtils.h>
#include "RadioProtocol.h"

class RadioTransport {
public:
  enum class TxResult : uint8_t {
    OK,
    FAILED,
    HARDWARE_FAULT
  };

  enum class ReceiveResult : uint8_t {
    NONE,
    MESSAGE_STARTED,
    MESSAGE_COMMITTED,
    MESSAGE_FAILED,
    MESSAGE_TIMEOUT,
    CONTROL,
    INVALID_PACKET
  };

  struct ReceiveEvent {
    ReceiveResult result;
    RadioProtocol::FrameType type = RadioProtocol::FrameType::INVALID;
    uint32_t value = 0;

    ReceiveEvent(ReceiveResult result,
                 RadioProtocol::FrameType type = RadioProtocol::FrameType::INVALID,
                 uint32_t value = 0)
      : result(result), type(type), value(value) {}
  };

  RadioTransport();

  // Configure the radio using the reset-latched configuration.
  // Return a specific fault cause, or nullptr on success.
  const __FlashStringHelper* begin();

  // Synchronous one-way transmission. OK does not imply remote delivery.
  TxResult transmitControl(RadioProtocol::FrameType type, uint32_t value);
  TxResult transmitMessage();

  // Check the deadline and process at most one frame. No waiting for data.
  ReceiveEvent serviceReceive();
  void cancelReceive();

private:
  static constexpr uint32_t MAX_RECV_TIME = 1000;
  static constexpr uint8_t INTER_FRAME_MS = 10;

  TxResult writeRadioPacket();
  ReceiveEvent receiveBegin();
  ReceiveEvent receiveData();
  ReceiveEvent receiveEnd();
  ReceiveEvent failReceive(ReceiveResult result);

  RF24 radio_;
  RadioProtocol::Frame commBuffer_ = {0};
  RadioProtocol::MessageMetadata expected_ = {};
  uint16_t receivedCRC_ = RadioProtocol::CRC_INITIAL;
  uint8_t nextIndex_ = 0;
  OneShotEvent receiveTimer_{MAX_RECV_TIME};
};

extern RadioTransport radioTransport;
