#pragma once
#include <cstdint>
#include <array>
#include <vector>
#include <deque>
#include <cstring>
#include <cassert>
enum rf24_pa_dbm_e {RF24_PA_MIN, RF24_PA_LOW, RF24_PA_HIGH, RF24_PA_MAX};
enum rf24_datarate_e {RF24_1MBPS};
extern void (*radioWriteHook)();
extern void (*radioAvailableHook)();
class RF24;
extern RF24* mockRadio;
class RF24 {
public:
  using Packet=std::array<uint8_t,32>;
  int starts=0, checks=0, rates=0, powerSets=0, channels=0, pipes=0, reads=0, availabilityChecks=0;
  bool beginOK=true, connected=true, rateOK=true, txOK=true;
  uint8_t selectedChannel=255, selectedPower=255;
  uint64_t selectedAddress=0;
  bool listening=false;
  bool autoAck=true;
  int retryCount=15, ackSets=0, retrySets=0;
  void setAutoAck(bool enabled) { autoAck=enabled; ++ackSets; }
  void setRetries(uint8_t, uint8_t count) { retryCount=count; ++retrySets; }
  std::vector<Packet> tx;
  std::deque<Packet> rx;
  RF24(int, int, uint32_t) { mockRadio=this; }
  bool begin() { ++starts; return beginOK; }
  bool isChipConnected() { ++checks; return connected; }
  bool setDataRate(rf24_datarate_e) { ++rates; return rateOK; }
  void setPALevel(rf24_pa_dbm_e power) { selectedPower=power; ++powerSets; }
  void setChannel(uint8_t ch) { selectedChannel=ch; ++channels; }
  void openWritingPipe(uint64_t id) { selectedAddress=id; assert(ackSets==1&&retrySets==1&&!autoAck&&retryCount==0); ++pipes; }
  void openReadingPipe(int, uint64_t id) { selectedAddress=id; assert(ackSets==1&&retrySets==1&&!autoAck&&retryCount==0); ++pipes; }
  void startListening() { listening=true; }
  void stopListening() { listening=false; }
  bool available() { ++availabilityChecks; if (radioAvailableHook) radioAvailableHook(); return !rx.empty(); }
  bool write(const void* b, int n) {
    if (radioWriteHook) radioWriteHook();
    Packet p{}; std::memcpy(p.data(),b,n); tx.push_back(p); return txOK;
  }
  void read(void* b, int n) {
    ++reads; std::memcpy(b,rx.front().data(),n); rx.pop_front();
  }
};
