#pragma once

#include <stddef.h>
#include <stdint.h>

namespace RadioProtocol {

constexpr uint8_t MAGIC = 0xD7;
constexpr uint8_t FRAME_SIZE = 32;
constexpr uint8_t DATA_OFFSET = 3;
constexpr uint8_t DATA_SIZE = FRAME_SIZE - DATA_OFFSET;
constexpr uint8_t MAX_MESSAGE_LENGTH = 240;
constexpr uint16_t CRC_INITIAL = 0xFFFF;

using Frame = uint8_t[FRAME_SIZE];

enum class FrameType : uint8_t {
  INVALID = 0,
  BEGIN = 0x11,
  DATA = 0x12,
  END = 0x13,
  MANUAL_SET = 0x20,
  MANUAL_REFRESH = 0x21,
  SPEED = 0x22,
  PAUSE = 0x23,
  FOLLOWER = 0x24
};

// These are decoded values, not wire-format structs.
struct MessageMetadata {
  uint8_t length;
  uint16_t crc;

  bool operator==(const MessageMetadata& other) const {
    return length == other.length && crc == other.crc;
  }
};

struct DataFragment {
  uint8_t index;
  uint8_t length;
  // View into the caller's frame; valid only until that frame is reused.
  const uint8_t* data;
};

// Return zero for an empty or out-of-range message, or an invalid fragment.
uint8_t fragmentCount(size_t length);
uint8_t fragmentLength(size_t length, size_t index);

// Successful encoders initialize all 32 bytes. Failed encoders leave the
// frame unchanged. The message source must be separate from the frame.
bool encodeBegin(Frame& frame, size_t length, uint16_t crc);
bool encodeData(Frame& frame, const uint8_t* message, size_t length, size_t index);
bool encodeEnd(Frame& frame, size_t length, uint16_t crc);
bool encodeControl(Frame& frame, FrameType type, uint32_t value);

// Classify only the header. A recognized type does not imply a valid body.
// Body decoders validate before assigning their output arguments.
FrameType decodeHeader(const Frame& frame);
// Metadata is structural; compare BEGIN/END and the computed text CRC at commit.
bool decodeMessageMetadata(const Frame& frame, MessageMetadata& metadata);
// MessageStore owns representability rules beyond non-NUL wire data.
bool decodeData(const Frame& frame, size_t messageLength, DataFragment& fragment);
// Timing-pair validation remains application policy.
bool decodeControl(const Frame& frame, uint32_t& value);

// CRC-16/CCITT-FALSE over the text bytes, with no reflection or final XOR.
// Pass CRC_INITIAL for the first fragment, then the previous result.
uint16_t updateCRC(uint16_t crc, const uint8_t* data, size_t length);
uint16_t calculateCRC(const uint8_t* data, size_t length);

} // namespace RadioProtocol
