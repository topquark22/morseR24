#include "RadioTransport.h"
#include <string.h>
#include "Configuration.h"
#include "MessageStore.h"
#include "SerialConsole.h"

namespace RP = RadioProtocol;
using Type = RP::FrameType;
using Result = RadioTransport::ReceiveResult;

static_assert(RP::MAX_MESSAGE_LENGTH == MessageStore::MESSAGE_SIZE, "Radio and storage capacities must agree");

RadioTransport radioTransport;

RadioTransport::RadioTransport()
  : radio_(Configuration::PIN_CE, Configuration::PIN_CSN, Configuration::SPI_SPEED) {
}

const __FlashStringHelper* RadioTransport::begin() {
  if (!configuration.radioEnabled()) {
    return nullptr;
  }
  const uint64_t deviceID = configuration.deviceID();
  const rf24_pa_dbm_e power = (rf24_pa_dbm_e) configuration.power();
  const uint8_t channel = configuration.channel();

  serialConsole.print(F("Radio starting as device ID 0x"));
  for (int shift = 32; shift >= 0; shift -= 8) {
    byte octet = (deviceID >> shift) & 0xFF;
    if (octet < 0x10) {
      serialConsole.print('0');
    }
    serialConsole.print(octet, HEX);
  }
  serialConsole.println();

 // power 0=RF24_PA_MIN, 1=RF24_PA_LOW, 2=RF24_PA_HIGH, 3=RF24_PA_MAX

  serialConsole.print(F("Power set to ")); serialConsole.println(power);

  serialConsole.print(F("Channel set to "));
  serialConsole.println(channel);

  if (!radio_.begin()) {
    return F("Radio initialization failed; check radio connection");
  }

  if (!radio_.isChipConnected()) {
    return F("Radio not connected");
  }

  // Data rate: Can set to RF24_1MBPS, RF24_2MBPS, RF24_250KBPS (nRF24L01+ only)
  if (!radio_.setDataRate(RF24_1MBPS)) {
    return F("Radio data rate configuration failed");
  }
  
  radio_.setPALevel(power);
  radio_.setChannel(channel);

  radio_.setAddressWidth(5);
  radio_.setPayloadSize(RP::FRAME_SIZE);
  radio_.setCRCLength(RF24_CRC_16);
  // This also disables ACK payloads in RF24 1.4.7.
  radio_.disableDynamicPayloads();

  // The radio link is one-way; disable hardware acknowledgments and retries.
  radio_.setAutoAck(false);
  radio_.setRetries(0, 0);
  radio_.flush_rx();
  radio_.flush_tx();
  receiveTimer_.begin();
  cancelReceive();

  if (configuration.transmitMode()) {
    radio_.openWritingPipe(deviceID); // Get NRF24L01 ready to transmit
    radio_.stopListening();
  } else { // recv mode
    radio_.openReadingPipe(1, deviceID); // Get NRF24L01 ready to receive
    radio_.startListening(); // Listen to see if information received
  }

  return nullptr;
}

RadioTransport::TxResult RadioTransport::writeRadioPacket() {
  if (radio_.write(commBuffer_, RP::FRAME_SIZE)) {
    return TxResult::OK;
  }
  serialConsole.println(F("Radio TX failed"));
  // RF24 can return from its hardware-failure deadline with CE still HIGH.
  // Stop TX before discarding a failed payload; never retry automatically.
  radio_.stopListening();
  if (!radio_.isChipConnected()) {
    return TxResult::HARDWARE_FAULT;
  }
  radio_.flush_tx();
  return TxResult::FAILED;
}

RadioTransport::TxResult RadioTransport::transmitControl(Type type, uint32_t value) {
  if (configuration.role() != Configuration::Role::MASTER) {
    return TxResult::OK;
  }
  if (!RP::encodeControl(commBuffer_, type, value)) {
    serialConsole.println(F("Invalid radio control value"));
    return TxResult::FAILED;
  }
  return writeRadioPacket();
}

RadioTransport::TxResult RadioTransport::transmitMessage() {
  if (configuration.role() != Configuration::Role::MASTER) {
    return TxResult::OK;
  }
  serialConsole.println(F("-- Transmitting message"));
  const byte* message = messageStore.message();
  const uint8_t length = messageStore.messageLength();
  const uint16_t crc = RP::calculateCRC(message, length);

  if (!RP::encodeBegin(commBuffer_, length, crc)) {
    return TxResult::FAILED;
  }
  TxResult result = writeRadioPacket();
  if (result != TxResult::OK) {
    return result;
  }
  const uint8_t count = RP::fragmentCount(length);
  for (uint8_t index = 0; index < count; index++) {
    if (!RP::encodeData(commBuffer_, message, length, index)) {
      serialConsole.println(F("Invalid radio message data"));
      return TxResult::FAILED;
    }
    delay(INTER_FRAME_MS);
    result = writeRadioPacket();
    if (result != TxResult::OK) {
      return result;
    }
  }
  if (!RP::encodeEnd(commBuffer_, length, crc)) {
    return TxResult::FAILED;
  }
  delay(INTER_FRAME_MS);
  return writeRadioPacket();
}

void RadioTransport::cancelReceive() {
  if (receiveTimer_.is_active()) {
    receiveTimer_.reset();
    messageStore.discardStaged();
  }
}

RadioTransport::ReceiveEvent RadioTransport::failReceive(Result result) {
  receiveTimer_.reset();
  messageStore.discardStaged();
  return {result};
}

RadioTransport::ReceiveEvent RadioTransport::receiveBegin() {
  RP::MessageMetadata metadata;
  if (!RP::decodeMessageMetadata(commBuffer_, metadata)) {
    return {Result::INVALID_PACKET, Type::BEGIN};
  }
  messageStore.beginStaging(MessageStore::Stage::RADIO);
  expected_ = metadata;
  nextIndex_ = 0;
  receivedCRC_ = RP::CRC_INITIAL;
  receiveTimer_.trigger();
  return {Result::MESSAGE_STARTED};
}

RadioTransport::ReceiveEvent RadioTransport::receiveData() {
  if (!receiveTimer_.is_active()) {
    return {Result::NONE};
  }
  if (!receiveTimer_.read()) {
    return failReceive(Result::MESSAGE_TIMEOUT);
  }
  RP::DataFragment fragment;
  if (!RP::decodeData(commBuffer_, expected_.length, fragment) ||
      fragment.index > nextIndex_) {
    return failReceive(Result::MESSAGE_FAILED);
  }
  if (fragment.index < nextIndex_) {
    const byte* accepted = messageStore.stagedMessage() + fragment.index * RP::DATA_SIZE;
    if (memcmp(accepted, fragment.data, fragment.length) != 0) {
      return failReceive(Result::MESSAGE_FAILED);
    }
    return {Result::NONE};
  }
  if (!messageStore.appendStaged(fragment.data, fragment.length)) {
    return failReceive(Result::MESSAGE_FAILED);
  }
  receivedCRC_ = RP::updateCRC(receivedCRC_, fragment.data, fragment.length);
  nextIndex_++;
  receiveTimer_.trigger();
  return {Result::NONE};
}

RadioTransport::ReceiveEvent RadioTransport::receiveEnd() {
  if (!receiveTimer_.is_active()) {
    return {Result::NONE};
  }
  RP::MessageMetadata metadata;
  if (!RP::decodeMessageMetadata(commBuffer_, metadata) || !(metadata == expected_) ||
      nextIndex_ != RP::fragmentCount(expected_.length) ||
      messageStore.stagedLength() != expected_.length || receivedCRC_ != expected_.crc) {
    return failReceive(Result::MESSAGE_FAILED);
  }
  if (!receiveTimer_.read()) {
    return failReceive(Result::MESSAGE_TIMEOUT);
  }
  receiveTimer_.reset();
  if (!messageStore.commitStaged()) {
    return failReceive(Result::MESSAGE_FAILED);
  }
  return {Result::MESSAGE_COMMITTED};
}

RadioTransport::ReceiveEvent RadioTransport::serviceReceive() {
  if (configuration.role() != Configuration::Role::SLAVE) {
    return {Result::NONE};
  }
  if (receiveTimer_.is_active() && !receiveTimer_.read()) {
    return failReceive(Result::MESSAGE_TIMEOUT);
  }
  if (!radio_.available()) {
    return {Result::NONE};
  }
  radio_.read(commBuffer_, RP::FRAME_SIZE);
  const Type type = RP::decodeHeader(commBuffer_);
  switch (type) {
    case Type::BEGIN:
      return receiveBegin();
    case Type::DATA:
      return receiveData();
    case Type::END:
      return receiveEnd();
    default: {
      uint32_t value;
      if (!RP::decodeControl(commBuffer_, value)) {
        return {Result::INVALID_PACKET, type};
      }
      return {Result::CONTROL, type, value};
    }
  }
}
