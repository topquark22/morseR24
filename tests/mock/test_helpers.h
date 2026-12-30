#pragma once
#include "Configuration.h"
#include <cassert>
#include "RF24.h"
#include "RadioProtocol.h"
#include <string>
#include <vector>

// Simulate a fresh configuration object when a test fixture changes hardware roles.
inline void selectConfiguration(bool useRadio, bool transmitter, unsigned bank=0) {
  pinInputs[Configuration::PIN_DISABLE_] = useRadio ? HIGH : LOW;
  pinInputs[Configuration::PIN_XRMODE] = transmitter ? HIGH : LOW;
  pinInputs[Configuration::PIN_ID1] = bank & 1 ? LOW : HIGH;
  pinInputs[Configuration::PIN_ID2] = bank & 2 ? LOW : HIGH;
  configuration = Configuration();
  assert(configuration.begin() == nullptr);
}

using Type = RadioProtocol::FrameType;
inline RF24::Packet packetFromFrame(const RadioProtocol::Frame& frame) {
  RF24::Packet packet;
  std::memcpy(packet.data(),frame,packet.size());
  return packet;
}
inline Type packetType(const RF24::Packet& packet) {
  RadioProtocol::Frame frame;
  std::memcpy(frame,packet.data(),packet.size());
  return RadioProtocol::decodeHeader(frame);
}
inline RF24::Packet radioControl(Type type,uint32_t value) {
  RadioProtocol::Frame frame{};
  if(!RadioProtocol::encodeControl(frame,type,value)) {
    // Construct an intentionally invalid control for rejection tests.
    frame[0]=RadioProtocol::MAGIC;
    frame[1]=static_cast<uint8_t>(type);
    for(int i=0;i<4;i++) frame[2+i]=value>>(8*i);
  }
  return packetFromFrame(frame);
}
inline uint32_t controlValue(const RF24::Packet& packet) {
  RadioProtocol::Frame frame;
  std::memcpy(frame,packet.data(),packet.size());
  uint32_t value;
  assert(RadioProtocol::decodeControl(frame,value));
  return value;
}
inline std::vector<RF24::Packet> messagePackets(const std::string& message) {
  namespace RP=RadioProtocol;
  RP::Frame frame;
  const auto* data=reinterpret_cast<const uint8_t*>(message.data());
  auto crc=RP::calculateCRC(data,message.size());
  assert(RP::encodeBegin(frame,message.size(),crc));
  std::vector<RF24::Packet> packets{packetFromFrame(frame)};
  for(unsigned i=0;i<RP::fragmentCount(message.size());i++) {
    assert(RP::encodeData(frame,data,message.size(),i));
    packets.push_back(packetFromFrame(frame));
  }
  assert(RP::encodeEnd(frame,message.size(),crc));
  packets.push_back(packetFromFrame(frame));
  return packets;
}
