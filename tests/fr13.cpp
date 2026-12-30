#include <cassert>
#include <cstring>
#include <iostream>
#include <limits>
#include "Application.h"
#include "Configuration.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "ManualControl.h"
#include "PlaybackEngine.h"
#include "SerialConsole.h"
#include "RadioTransport.h"
#include "test_helpers.h"
#include "playback_clock.h"
#include "EEPROM.h"

SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs, pinWrites;
std::vector<uint32_t> delays;

using Phase = std::pair<bool, uint64_t>;
using Timeline = std::vector<Phase>;
const uint32_t T = 100, P = 1000;
static unsigned cases = 0;

static void collect(const std::string& s) {
  assert(s.size() <= MessageStore::MESSAGE_SIZE);
  playbackEngine.setEnabled(false);
  messageStore.beginStaging(MessageStore::Stage::RADIO);
  assert(messageStore.appendStaged(reinterpret_cast<const byte*>(s.data()),s.size()));
  assert(messageStore.commitStaged());
  phases.clear();
  delays.clear();
  gpioEvents.clear();
  Serial.output.clear();
  playbackEngine.setEnabled(true);
  collectPlaybackCycle();
  assert(delays.empty());
}

static void check(const std::string& s, std::initializer_list<int> expected, unsigned blinks = 0) {
  collect(s);
  Timeline actual, want;
  unsigned redCount = 0;
  unsigned onCount = 0;
  for (auto phase : phases) {
    bool on, red;
    uint32_t ms;
    std::tie(on, red, ms) = phase;
    assert(!on || !red);
    if (red) {
      ++redCount;
      assert(ms == T);
    }
    if (!actual.empty() && actual.back().first == on) actual.back().second += ms;
    else actual.emplace_back(on, ms);
  }
  for (int d : expected) {
    want.emplace_back(d > 0, uint64_t(d > 0 ? d : -d) * T);
    if (d > 0) ++onCount;
  }
  if (!s.empty()) {
    if (!want.empty() && !want.back().first) want.back().second += P;
    else want.emplace_back(false, P);
  }
  if (actual != want) {
    std::cerr << "Mismatch: [" << s << "]\nwant:";
    for (auto p : want) std::cerr << " " << (p.first ? '+' : '-') << p.second;
    std::cerr << "\nactual:";
    for (auto p : actual) std::cerr << " " << (p.first ? '+' : '-') << p.second;
    std::cerr << "\n";
    std::abort();
  }
  unsigned activeWrites = 0;
  for (auto e : gpioEvents) {
    if (std::get<0>(e) == 'D' && std::get<1>(e) == Configuration::PIN_OUT_ && std::get<2>(e) == LOW) ++activeWrites;
  }
  assert(activeWrites == onCount);
  assert(redCount == blinks);
  assert(pinWrites[Configuration::PIN_OUT_] == HIGH && pinWrites[Configuration::PIN_OUT] == 0);
  ++cases;
}

int main() {
  pinInputs.fill(HIGH);
  pinWrites.fill(LOW);
  selectConfiguration(false,true);
  assert(messageStore.setSpeed(T)); assert(messageStore.setPause(P));
#ifdef _MORSER24_USE_PWM
  outputController.initPWM();
#endif
  outputController.setOutput(false);
  outputController.setErrorIndicator(false);
  playbackEngine.setEnabled(true);
  check("EE", {1,-3,1,-3});
  check("E E", {1,-7,1,-3});
  check("E  E", {1,-14,1,-3});
  check("E   E", {1,-21,1,-3});
  check(" E", {-7,1,-3});
  check("  E", {-14,1,-3});
  check("E ", {1,-7});
  check("E  ", {1,-14});
  check(" ", {-7});
  check("   ", {-21});
  check("", {});
  check("_$#%_", {});
  check("E$_ E", {1,-7,1,-3});
  check("E$#%_ E", {1,-7,1,-3});
  check("E _ E", {1,-14,1,-3});
  check("E$ _E", {1,-9,1,-3});
  check("E# _ E", {1,-16,1,-3});
  check("E% _ E", {1,-22,1,-3});
  check("$0_ E", {1,-1,1,-1,1,-1,1,-14,1,-3});
  check("#1_ E", {1,-10,1,-3});
  check("%a_ E", {1,-11,1,-3});
  check("%1_ E", {1,-14,1,-3});
  check("E* E", {1,-15,1,-3},1);
  assert(Serial.output.find("E** E") != std::string::npos);
  check("E$g_ E", {1,-19,1,-3},1);
  check("E#x_ E", {1,-15,1,-3},1);
  check("E%,_ E", {1,-13,1,-3},1);
  check("$0f", {1,-1,1,-1,1,-1,1,-7,3,-1,3,-1,3,-1,3,-7});
  check("$0F", {1,-1,1,-1,1,-1,1,-7,3,-1,3,-1,3,-1,3,-7});
  check("$5", {1,-1,3,-1,1,-1,3,-7});
  check("$0 1", {1,-1,1,-1,1,-1,1,-13,1,-1,1,-1,1,-1,3,-7});
  check("#20", {1,-1,1,-3,3,-3});
  check("#1 2", {1,-9,1,-1,1,-3});
  check("%a1", {1,-4,1,-7});
  check("%A 1", {1,-16,1,-7});
  check("%a,1", {1,-7,1,-7},1);
  check("SOS", {1,-1,1,-1,1,-3,3,-1,3,-1,3,-3,1,-1,1,-1,1,-3});
  check("a?", {1,-1,3,-3,1,-1,1,-1,3,-1,3,-1,1,-1,1,-3});
  check(" E", {-7,1,-3});
  check(" E", {-7,1,-3});
  check("#1", {1,-3});
  check("E", {1,-3});
  outputController.setOutput(true);
  check(" ", {-7}); // clear manual ON before whitespace-only playback.
  // Test the maximum permitted dot duration without overflowing a delay.
  auto field=[](int offset,uint32_t v){ for(int i=0;i<4;i++) EEPROM.data[offset+i]=(v>>(8*i))&255; };
  EEPROM.data[0]=0; field(0xf0,UINT32_MAX/12); field(0xf4,UINT32_MAX); field(0xf8,0);
  bool initialized; assert(messageStore.begin(initialized)==nullptr && !initialized);
  collect(" E  % ");
  Timeline actual;
  for (auto phase : phases) {
    bool on, red;
    uint32_t ms;
    std::tie(on, red, ms) = phase;
    assert(!red);
    if (!actual.empty() && actual.back().first == on) actual.back().second += ms;
    else actual.emplace_back(on, ms);
  }
  const uint64_t dot = messageStore.dotDuration();
  assert((actual == Timeline{{false,7*dot},{true,dot},{false,26*dot+UINT32_MAX}}));
  std::cout << cases << " waveform/diagnostic cases and maximum timing passed\n";
}
