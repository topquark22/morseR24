#include "RadioProtocol.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <iostream>
#include <iterator>
#include <limits>
#include <random>

namespace RP = RadioProtocol;
using RP::Frame;
using Type = RP::FrameType;

static const Type types[] = {
  Type::BEGIN, Type::DATA, Type::END, Type::MANUAL_SET,
  Type::MANUAL_REFRESH, Type::SPEED, Type::PAUSE, Type::FOLLOWER
};

struct GuardedFrame {
  uint8_t before[8];
  Frame frame;
  uint8_t after[8];

  GuardedFrame() {
    memset(before, 0xA5, sizeof(before));
    memset(frame, 0xA5, sizeof(frame));
    memset(after, 0xA5, sizeof(after));
  }

  void check() const {
    for (uint8_t b : before) assert(b == 0xA5);
    for (uint8_t b : after) assert(b == 0xA5);
  }
};

static void expectFrame(const GuardedFrame& actual, const Frame& expected) {
  assert(memcmp(actual.frame, expected, sizeof(expected)) == 0);
  actual.check();
}

static void goldenFrames() {
  GuardedFrame g;
  const uint8_t text[] = {'E'};
  const Frame begin = {0xD7, 0x11, 1, 0x91, 0xF9};
  const Frame data = {0xD7, 0x12, 0, 0x45};
  const Frame end = {0xD7, 0x13, 1, 0x91, 0xF9};
  const Frame set = {0xD7, 0x20, 1};
  const Frame refresh = {0xD7, 0x21, 0};
  const Frame speed = {0xD7, 0x22, 0x12, 0x34, 0x56, 0x78};
  const Frame pause = {0xD7, 0x23, 0x78, 0x56, 0x34, 0x12};
  const Frame follower = {0xD7, 0x24, 1};
  assert(RP::encodeBegin(g.frame, 1, 0xF991)); expectFrame(g, begin);
  assert(RP::decodeHeader(g.frame) == Type::BEGIN);
  RP::MessageMetadata metadata{};
  assert(RP::decodeMessageMetadata(g.frame, metadata));
  assert(metadata.length == 1 && metadata.crc == 0xF991);
  assert(RP::encodeData(g.frame, text, 1, 0)); expectFrame(g, data);
  assert(RP::decodeHeader(g.frame) == Type::DATA);
  RP::DataFragment fragment{};
  assert(RP::decodeData(g.frame, 1, fragment));
  assert(fragment.index == 0 && fragment.length == 1);
  assert(fragment.data == g.frame + 3 && fragment.data[0] == 'E');
  assert(RP::encodeEnd(g.frame, 1, 0xF991)); expectFrame(g, end);
  assert(RP::decodeHeader(g.frame) == Type::END);
  RP::MessageMetadata final{};
  assert(RP::decodeMessageMetadata(g.frame, final) && final == metadata);
  final.crc ^= 1;
  assert(!(final == metadata));
  final.crc ^= 1;
  final.length++;
  assert(!(final == metadata));
  assert(RP::encodeControl(g.frame, Type::MANUAL_SET, 1)); expectFrame(g, set);
  assert(RP::encodeControl(g.frame, Type::MANUAL_REFRESH, 0)); expectFrame(g, refresh);
  assert(RP::encodeControl(g.frame, Type::SPEED, 0x78563412UL)); expectFrame(g, speed);
  assert(RP::encodeControl(g.frame, Type::PAUSE, 0x12345678UL)); expectFrame(g, pause);
  assert(RP::encodeControl(g.frame, Type::FOLLOWER, 1)); expectFrame(g, follower);
  const Frame emptyBegin = {0xD7, 0x11, 0, 0xFF, 0xFF};
  const Frame emptyEnd = {0xD7, 0x13, 0, 0xFF, 0xFF};
  assert(RP::encodeBegin(g.frame, 0, RP::CRC_INITIAL)); expectFrame(g, emptyBegin);
  assert(RP::encodeEnd(g.frame, 0, RP::CRC_INITIAL)); expectFrame(g, emptyEnd);
}

static void crcVectors() {
  assert(RP::calculateCRC(nullptr, 0) == 0xFFFF);
  const uint8_t digits[] = "123456789";
  assert(RP::calculateCRC(digits, 9) == 0x29B1);
  const uint8_t e[] = {'E'};
  assert(RP::calculateCRC(e, 1) == 0xF991);
  const uint8_t modifiers[] = "#11 11_$ A %K";
  assert(RP::calculateCRC(modifiers, sizeof(modifiers) - 1) == 0x5558);
  uint8_t message[240];
  for (size_t i = 0; i < sizeof(message); i++) message[i] = i + 1;
  // Independently generated CRC-16/CCITT-FALSE vectors.
  assert(RP::calculateCRC(message, 29) == 0xF477);
  assert(RP::calculateCRC(message, 120) == 0x7F04);
  assert(RP::calculateCRC(message, 239) == 0x739D);
  assert(RP::calculateCRC(message, 240) == 0x3CEB);
  for (size_t split = 0; split <= sizeof(message); split++) {
    uint16_t crc = RP::updateCRC(RP::CRC_INITIAL, message, split);
    assert(RP::updateCRC(crc, message + split, sizeof(message) - split) == 0x3CEB);
    assert(RP::updateCRC(crc, nullptr, 0) == crc);
  }
  for (size_t i = 0; i < sizeof(message); i++) {
    for (unsigned bit = 0; bit < 8; bit++) {
      message[i] ^= 1U << bit;
      assert(RP::calculateCRC(message, sizeof(message)) != 0x3CEB);
      message[i] ^= 1U << bit;
    }
  }
}

static bool isBoolean(Type type) {
  return type == Type::MANUAL_SET || type == Type::MANUAL_REFRESH ||
      type == Type::FOLLOWER;
}

static bool isTiming(Type type) {
  return type == Type::SPEED || type == Type::PAUSE;
}

static bool isMetadata(Type type) {
  return type == Type::BEGIN || type == Type::END;
}

static void checkInvalidEncoders() {
  GuardedFrame g;
  const Frame before = {
    0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5,
    0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5,
    0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5,
    0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5
  };
  const uint8_t e[] = {'E'};
  const uint8_t nul[] = {0};
  for (size_t length : {size_t(241), size_t(255), size_t(256),
                        std::numeric_limits<size_t>::max()}) {
    assert(RP::fragmentCount(length) == 0);
    assert(RP::fragmentLength(length, 0) == 0);
    assert(!RP::encodeBegin(g.frame, length, 0));
    assert(!RP::encodeEnd(g.frame, length, 0));
    assert(!RP::encodeData(g.frame, e, length, 0));
    expectFrame(g, before);
  }
  assert(!RP::encodeData(g.frame, e, 0, 0));
  assert(!RP::encodeData(g.frame, nullptr, 1, 0));
  assert(!RP::encodeData(g.frame, nul, 1, 0));
  uint8_t text[30];
  memset(text, 'E', sizeof(text));
  for (size_t i = 0; i < sizeof(text); i++) {
    text[i] = 0;
    assert(!RP::encodeData(g.frame, text, sizeof(text), i / 29));
    expectFrame(g, before);
    text[i] = 'E';
  }
  for (size_t index : {size_t(1), size_t(255), size_t(256),
                       std::numeric_limits<size_t>::max()}) {
    assert(RP::fragmentLength(1, index) == 0);
    assert(!RP::encodeData(g.frame, e, 1, index));
  }
  for (unsigned raw = 0; raw < 256; raw++) {
    Type type = static_cast<Type>(raw);
    if (!isBoolean(type) && !isTiming(type)) {
      assert(!RP::encodeControl(g.frame, type, 0));
    }
  }
  for (Type type : types) {
    if (isBoolean(type)) {
      for (uint32_t value = 2; value <= 256; value++) {
        assert(!RP::encodeControl(g.frame, type, value));
      }
      assert(!RP::encodeControl(g.frame, type, UINT32_MAX));
    }
  }
  expectFrame(g, before);
}

static void headerAndControlValidation() {
  GuardedFrame g;
  for (unsigned marker = 0; marker < 256; marker++) {
    g.frame[0] = marker;
    for (Type type : types) {
      g.frame[1] = static_cast<uint8_t>(type);
      assert(RP::decodeHeader(g.frame) == (marker == 0xD7 ? type : Type::INVALID));
    }
  }
  g.frame[0] = 0xD7;
  for (unsigned raw = 0; raw < 256; raw++) {
    g.frame[1] = raw;
    Type type = static_cast<Type>(raw);
    const bool known = std::find(std::begin(types), std::end(types), type) != std::end(types);
    assert(RP::decodeHeader(g.frame) == (known ? type : Type::INVALID));
  }

  for (Type type : types) {
    if (isMetadata(type)) {
      for (unsigned length = 241; length < 256; length++) {
        memset(g.frame, 0, sizeof(g.frame));
        g.frame[0] = 0xD7;
        g.frame[1] = static_cast<uint8_t>(type);
        g.frame[2] = length;
        RP::MessageMetadata metadata{42, 0xBEEF};
        assert(!RP::decodeMessageMetadata(g.frame, metadata));
        assert(metadata.length == 42 && metadata.crc == 0xBEEF);
      }
      assert(RP::encodeBegin(g.frame, 240, 0xABCD));
      g.frame[1] = static_cast<uint8_t>(type);
      for (size_t i = 5; i < sizeof(g.frame); i++) {
        g.frame[i] = 1;
        RP::MessageMetadata metadata{42, 0xBEEF};
        assert(!RP::decodeMessageMetadata(g.frame, metadata));
        assert(metadata.length == 42 && metadata.crc == 0xBEEF);
        g.frame[i] = 0;
      }
    }
    if (!isBoolean(type) && !isTiming(type)) continue;
    const uint8_t width = isBoolean(type) ? 1 : 4;
    for (uint32_t value : {0UL, 1UL, 255UL, 256UL, 0x12345678UL, 0xFFFFFFFFUL}) {
      if (width == 1 && value > 1) continue;
      assert(RP::encodeControl(g.frame, type, value));
      assert(RP::decodeHeader(g.frame) == type);
      uint32_t decoded = value ^ 1;
      assert(RP::decodeControl(g.frame, decoded) && decoded == value);
      for (size_t i = 2 + width; i < sizeof(g.frame); i++) {
        g.frame[i] = 0xFF;
        decoded = value ^ 1;
        assert(!RP::decodeControl(g.frame, decoded) && decoded == (value ^ 1));
        g.frame[i] = 0;
      }
    }
    if (width == 1) {
      for (unsigned raw = 2; raw < 256; raw++) {
        g.frame[2] = raw;
        uint32_t value = 17;
        assert(!RP::decodeControl(g.frame, value) && value == 17);
      }
    }
    g.check();
  }
}

static size_t allMessageLengths() {
  GuardedFrame g;
  uint8_t message[240];
  size_t fragments = 0;
  for (size_t i = 0; i < sizeof(message); i++) message[i] = i + 1;
  for (size_t length = 0; length <= sizeof(message); length++) {
    const size_t count = length / 29 + (length % 29 != 0);
    const uint16_t crc = RP::calculateCRC(message, length);
    assert(RP::fragmentCount(length) == count);
    assert(RP::encodeBegin(g.frame, length, crc));
    RP::MessageMetadata begin{};
    assert(RP::decodeMessageMetadata(g.frame, begin));
    assert(begin.length == length && begin.crc == crc);
    uint16_t assembledCRC = RP::CRC_INITIAL;
    size_t received = 0;
    for (size_t index = 0; index < 256; index++) {
      Frame prior;
      memcpy(prior, g.frame, sizeof(prior));
      const uint8_t expected = index < count ? std::min<size_t>(29, length - 29 * index) : 0;
      assert(RP::fragmentLength(length, index) == expected);
      if (expected == 0) {
        assert(!RP::encodeData(g.frame, message, length, index));
        expectFrame(g, prior);
        memset(g.frame, 0, sizeof(g.frame));
        g.frame[0] = 0xD7;
        g.frame[1] = 0x12;
        g.frame[2] = index;
        RP::DataFragment rejected{42, 43, message};
        assert(!RP::decodeData(g.frame, length, rejected));
        assert(rejected.index == 42 && rejected.length == 43 && rejected.data == message);
        continue;
      }
      assert(RP::encodeData(g.frame, message, length, index));
      Frame wanted = {0xD7, 0x12, static_cast<uint8_t>(index)};
      memcpy(wanted + 3, message + 29 * index, expected);
      expectFrame(g, wanted);
      RP::DataFragment fragment{};
      assert(RP::decodeData(g.frame, length, fragment));
      assert(fragment.index == index && fragment.length == expected);
      assert(fragment.data == g.frame + 3);
      assert(memcmp(fragment.data, message + received, expected) == 0);
      assembledCRC = RP::updateCRC(assembledCRC, fragment.data, expected);
      received += expected;
      fragments++;
      for (size_t i = 3; i < sizeof(g.frame); i++) {
        const uint8_t saved = g.frame[i];
        g.frame[i] = i < size_t(3 + expected) ? 0 : 0x01;
        RP::DataFragment rejected{42, 43, message};
        assert(!RP::decodeData(g.frame, length, rejected));
        assert(rejected.index == 42 && rejected.length == 43 && rejected.data == message);
        g.frame[i] = saved;
      }
    }
    assert(received == length && assembledCRC == crc);
    assert(RP::encodeEnd(g.frame, length, crc));
    RP::MessageMetadata end{};
    assert(RP::decodeMessageMetadata(g.frame, end) && end == begin);
    g.check();
  }
  // The codec preserves non-NUL octets. The leading 0xFF erased-bank sentinel
  // rule is deliberately left to MessageStore, not duplicated here.
  const uint8_t erased[] = {0xFF};
  assert(RP::encodeData(g.frame, erased, 1, 0));
  RP::DataFragment fragment{};
  assert(RP::decodeData(g.frame, 1, fragment) && fragment.data[0] == 0xFF);
  for (size_t length : {size_t(0), size_t(241), size_t(256),
                        std::numeric_limits<size_t>::max()}) {
    assert(!RP::decodeData(g.frame, length, fragment));
  }
  return fragments;
}

static void malformedFrames() {
  std::mt19937 rng(0xD7);
  GuardedFrame g;
  for (unsigned n = 0; n < 20000; n++) {
    for (uint8_t& b : g.frame) b = rng() & 255;
    if (n % 2 == 0) {
      g.frame[0] = 0xD7;
      g.frame[1] = static_cast<uint8_t>(types[(n / 2) % 8]);
    }
    const size_t length = rng() % 256;
    Frame before;
    memcpy(before, g.frame, sizeof(before));
    const Type raw = static_cast<Type>(g.frame[1]);
    const Type type = RP::decodeHeader(g.frame);
    const bool header = g.frame[0] == 0xD7 &&
        std::find(std::begin(types), std::end(types), raw) != std::end(types);
    assert(type == (header ? raw : Type::INVALID));
    RP::MessageMetadata metadata{42, 0xBEEF};
    const auto zeroFrom = [&](size_t start) {
      return std::all_of(g.frame + start, g.frame + 32, [](uint8_t b) { return b == 0; });
    };
    const bool metaValid = header && isMetadata(type) && g.frame[2] <= 240 && zeroFrom(5);
    assert(RP::decodeMessageMetadata(g.frame, metadata) == metaValid);
    if (metaValid) {
      assert(metadata.length == g.frame[2] && metadata.crc == g.frame[3] + 256U * g.frame[4]);
    } else {
      assert(metadata.length == 42 && metadata.crc == 0xBEEF);
    }
    uint32_t value = 17;
    const bool ctrlValid = header &&
        ((isBoolean(type) && g.frame[2] <= 1 && zeroFrom(3)) ||
         (isTiming(type) && zeroFrom(6)));
    assert(RP::decodeControl(g.frame, value) == ctrlValid);
    if (!ctrlValid) assert(value == 17);
    RP::DataFragment fragment{42, 43, nullptr};
    size_t count = 0;
    if (length <= 240 && size_t(g.frame[2]) * 29 < length) {
      count = std::min<size_t>(29, length - size_t(g.frame[2]) * 29);
    }
    const bool dataValid = header && type == Type::DATA && count > 0 &&
        std::all_of(g.frame + 3, g.frame + 3 + count, [](uint8_t b) { return b != 0; }) &&
        zeroFrom(3 + count);
    assert(RP::decodeData(g.frame, length, fragment) == dataValid);
    if (dataValid) {
      assert(fragment.index == g.frame[2] && fragment.length == count && fragment.data == g.frame + 3);
    } else {
      assert(fragment.index == 42 && fragment.length == 43 && fragment.data == nullptr);
    }
    expectFrame(g, before);
  }
}

int main() {
  goldenFrames();
  crcVectors();
  checkInvalidEncoders();
  headerAndControlValidation();
  const size_t fragments = allMessageLengths();
  malformedFrames();
  std::cout << "8 golden frame types, 241 message lengths, " << fragments
            << " valid fragments, CRC vectors, all fragment indices, malformed fields and "
            << "20000 generated frame cases passed\n";
}
