#include "RadioProtocol.h"
#include <string.h>

namespace RadioProtocol {

static void initFrame(Frame& frame, FrameType type) {
  memset(frame, 0, FRAME_SIZE);
  frame[0] = MAGIC;
  frame[1] = static_cast<uint8_t>(type);
}

static bool hasZeroPadding(const Frame& frame, uint8_t start) {
  for (uint8_t i = start; i < FRAME_SIZE; i++) {
    if (frame[i] != 0) {
      return false;
    }
  }
  return true;
}

uint8_t fragmentCount(size_t length) {
  if (length > MAX_MESSAGE_LENGTH) {
    return 0;
  }
  return static_cast<uint8_t>((length + DATA_SIZE - 1) / DATA_SIZE);
}

uint8_t fragmentLength(size_t length, size_t index) {
  if (index >= fragmentCount(length)) {
    return 0;
  }
  const size_t remaining = length - index * DATA_SIZE;
  return remaining > DATA_SIZE ? DATA_SIZE : static_cast<uint8_t>(remaining);
}

static bool encodeMetadata(Frame& frame, FrameType type, size_t length, uint16_t crc) {
  if (length > MAX_MESSAGE_LENGTH) {
    return false;
  }
  initFrame(frame, type);
  frame[2] = static_cast<uint8_t>(length);
  frame[3] = static_cast<uint8_t>(crc & 0xFF);
  frame[4] = static_cast<uint8_t>(crc >> 8);
  return true;
}

bool encodeBegin(Frame& frame, size_t length, uint16_t crc) {
  return encodeMetadata(frame, FrameType::BEGIN, length, crc);
}

bool encodeData(Frame& frame, const uint8_t* message, size_t length, size_t index) {
  const uint8_t count = fragmentLength(length, index);
  if (count == 0 || message == nullptr) {
    return false;
  }
  const uint8_t* data = message + index * DATA_SIZE;
  for (uint8_t i = 0; i < count; i++) {
    if (data[i] == 0) {
      return false;
    }
  }
  initFrame(frame, FrameType::DATA);
  frame[2] = static_cast<uint8_t>(index);
  memcpy(frame + DATA_OFFSET, data, count);
  return true;
}

bool encodeEnd(Frame& frame, size_t length, uint16_t crc) {
  return encodeMetadata(frame, FrameType::END, length, crc);
}

static uint8_t controlWidth(FrameType type) {
  switch (type) {
    case FrameType::MANUAL_SET:
    case FrameType::MANUAL_REFRESH:
    case FrameType::FOLLOWER:
      return 1;
    case FrameType::SPEED:
    case FrameType::PAUSE:
      return 4;
    default:
      return 0;
  }
}

bool encodeControl(Frame& frame, FrameType type, uint32_t value) {
  const uint8_t width = controlWidth(type);
  if (width == 0 || (width == 1 && value > 1)) {
    return false;
  }
  initFrame(frame, type);
  for (uint8_t i = 0; i < width; i++) {
    frame[2 + i] = static_cast<uint8_t>(value & 0xFF);
    value >>= 8;
  }
  return true;
}

FrameType decodeHeader(const Frame& frame) {
  if (frame[0] != MAGIC) {
    return FrameType::INVALID;
  }
  switch (static_cast<FrameType>(frame[1])) {
    case FrameType::BEGIN:
    case FrameType::DATA:
    case FrameType::END:
    case FrameType::MANUAL_SET:
    case FrameType::MANUAL_REFRESH:
    case FrameType::SPEED:
    case FrameType::PAUSE:
    case FrameType::FOLLOWER:
      return static_cast<FrameType>(frame[1]);
    default:
      return FrameType::INVALID;
  }
}

bool decodeMessageMetadata(const Frame& frame, MessageMetadata& metadata) {
  const FrameType type = decodeHeader(frame);
  if ((type != FrameType::BEGIN && type != FrameType::END) ||
      frame[2] > MAX_MESSAGE_LENGTH || !hasZeroPadding(frame, 5)) {
    return false;
  }
  metadata.length = frame[2];
  metadata.crc = uint16_t(frame[3]) | (uint16_t(frame[4]) << 8);
  return true;
}

bool decodeData(const Frame& frame, size_t messageLength, DataFragment& fragment) {
  if (decodeHeader(frame) != FrameType::DATA) {
    return false;
  }
  const uint8_t index = frame[2];
  const uint8_t count = fragmentLength(messageLength, index);
  if (count == 0 || !hasZeroPadding(frame, DATA_OFFSET + count)) {
    return false;
  }
  for (uint8_t i = 0; i < count; i++) {
    if (frame[DATA_OFFSET + i] == 0) {
      return false;
    }
  }
  fragment.index = index;
  fragment.length = count;
  fragment.data = frame + DATA_OFFSET;
  return true;
}

bool decodeControl(const Frame& frame, uint32_t& value) {
  const uint8_t width = controlWidth(decodeHeader(frame));
  if (width == 0 || (width == 1 && frame[2] > 1) ||
      !hasZeroPadding(frame, 2 + width)) {
    return false;
  }
  uint32_t decoded = 0;
  for (uint8_t i = 0; i < width; i++) {
    decoded |= uint32_t(frame[2 + i]) << (8 * i);
  }
  value = decoded;
  return true;
}

uint16_t updateCRC(uint16_t crc, const uint8_t* data, size_t length) {
  for (size_t i = 0; i < length; i++) {
    crc ^= uint16_t(data[i]) << 8;
    for (uint8_t bit = 0; bit < 8; bit++) {
      if (crc & 0x8000U) {
        crc = static_cast<uint16_t>((crc << 1) ^ 0x1021U);
      } else {
        crc = static_cast<uint16_t>(crc << 1);
      }
    }
  }
  return crc;
}

uint16_t calculateCRC(const uint8_t* data, size_t length) {
  return updateCRC(CRC_INITIAL, data, length);
}

} // namespace RadioProtocol
