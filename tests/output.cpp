#include "OutputController.h"
#include <cassert>
#include <iostream>

SerialMock Serial;
std::array<int,22> pinInputs, pinWrites;
std::vector<uint32_t> delays;

using C = Configuration;
static void assertOff() {
  assert(pinWrites[C::PIN_OUT]==LOW && pinWrites[C::PIN_OUT_]==HIGH);
}
static void indicators(bool state) {
  assert(pinWrites[C::PIN_RED]==state && pinWrites[C::PIN_OUT2]==state);
}
int main() {
  OutputController out;
  pinWrites.fill(-1); gpioEvents.clear(); adcReads=0;
  out.begin();
  const std::vector<std::tuple<char,int,int>> preload={
    {'D',C::PIN_OUT,LOW},{'D',C::PIN_OUT_,HIGH},{'D',C::PIN_OUT2,LOW},{'D',C::PIN_RED,LOW},
    {'M',C::PIN_RED,OUTPUT},{'M',C::PIN_OUT,OUTPUT},{'M',C::PIN_OUT_,OUTPUT},{'M',C::PIN_OUT2,OUTPUT}
  };
  assert(gpioEvents==preload && adcReads==0);
  assertOff(); indicators(false); assert(!out.logicalSignal()&&!out.faultActive()&&!out.serviceFault());
  // The class has no serial, radio, or EEPROM dependency.
  out.setFollower(true);
#ifdef _MORSER24_USE_PWM
  adcRaw=0; out.initPWM();
#endif
  out.setOutput(true);
  assert(out.logicalSignal() && pinWrites[C::PIN_OUT_]==LOW && pinWrites[C::PIN_OUT2]==HIGH);
#ifdef _MORSER24_USE_PWM
  assert(pinWrites[C::PIN_OUT]==LOW);
#else
  assert(pinWrites[C::PIN_OUT]==HIGH);
#endif
  // Held output still has the Phase 2 ADC behavior: no new sampling from idle fault service.
  int reads=adcReads; adcRaw=1023; mockMillis+=1000; gpioEvents.clear();
  assert(!out.serviceFault() && gpioEvents.empty() && adcReads==reads);
  // Radio startup is an initialization-only indication with primary output OFF.
  out.setOutput(false);
  const std::vector<std::tuple<char,int,int>> pulse={
    {'D',C::PIN_OUT2,HIGH},{'D',C::PIN_RED,HIGH},
    {'D',C::PIN_RED,LOW},{'D',C::PIN_OUT2,LOW}
  };
  for(bool follower:{false,true}) for(bool master:{false,true}) {
    out.setFollower(follower);
    gpioEvents.clear(); delays.clear(); phases.clear(); delayFollowerLevels.clear();
    reads=adcReads;
    out.blinkRadioStartup(master);
    auto expected=pulse;
    if(!master) expected.insert(expected.end(),pulse.begin(),pulse.end());
    assert(gpioEvents==expected && adcReads==reads);
    assertOff(); indicators(false); assert(!out.logicalSignal());
    assert(delays==(master?std::vector<uint32_t>{100}:std::vector<uint32_t>{100,100,100}));
    assert(delayFollowerLevels==(master?std::vector<bool>{true}:std::vector<bool>{true,false,true}));
    assert(phases.size()==delays.size());
    for(size_t i=0;i<phases.size();i++) {
      assert(!std::get<0>(phases[i]) && std::get<1>(phases[i])==delayFollowerLevels[i]);
    }
    // The next ordinary assertion must still use the unchanged follower setting.
    out.setOutput(true); assert(out.logicalSignal()&&pinWrites[C::PIN_OUT2]==follower);
    out.setOutput(false); assertOff(); indicators(false);
  }
  out.setOutput(true); out.setFollower(false); indicators(false); assert(out.logicalSignal());
  // The communication-error pulse supersedes an informational blink, including across rollover.
  mockMillis=UINT32_MAX-500; delays.clear();
  out.startInvalidBlink(2000);
  assert(pinWrites[C::PIN_RED]==HIGH && pinWrites[C::PIN_OUT2]==LOW);
  out.setErrorIndicator(true); indicators(true); assert(out.logicalSignal());
  mockMillis+=500; gpioEvents.clear();
  out.setErrorIndicator(true); out.startInvalidBlink(2000); out.serviceStatus();
  assert(!out.serviceFault()); indicators(true); assert(delays.empty() && gpioEvents.empty());
  out.setFollower(true); indicators(true);
  mockMillis+=499; out.serviceStatus(); indicators(true);
  ++mockMillis; out.serviceStatus();
  assert(pinWrites[C::PIN_RED]==LOW && pinWrites[C::PIN_OUT2]==HIGH);
  assert(out.logicalSignal());
  // Fresh errors get a new pulse; expiration uses the current, not the saved, signal/follower.
  for(bool signal:{false,true}) for(bool follower:{false,true}) {
    out.setErrorIndicator(true); indicators(true);
    out.setOutput(signal); out.setFollower(follower); indicators(true);
    mockMillis+=999; out.serviceStatus(); indicators(true);
    gpioEvents.clear(); ++mockMillis; out.serviceStatus();
    assert(pinWrites[C::PIN_RED]==LOW && pinWrites[C::PIN_OUT2]==(signal&&follower));
    assert(out.logicalSignal()==signal);
    for(auto e:gpioEvents) assert(std::get<1>(e)==C::PIN_RED || std::get<1>(e)==C::PIN_OUT2);
    gpioEvents.clear(); out.serviceStatus(); assert(gpioEvents.empty()&&delays.empty());
  }
  out.setOutput(false); assertOff(); indicators(false);
  out.setOutput(true); mockMillis=UINT32_MAX-100;
  out.setErrorIndicator(true); out.latchFault(true); assert(out.faultActive()); assertOff(); indicators(true);
  mockMillis+=249; assert(out.serviceFault()); indicators(true);
  mockMillis+=1; assert(out.serviceFault()); indicators(false);
  out.setErrorIndicator(true); out.startInvalidBlink(100); out.serviceStatus(); indicators(false);
  reads=adcReads; out.setOutput(true); assertOff(); indicators(false); assert(!out.logicalSignal() && adcReads==reads);
  mockMillis+=250; assert(out.serviceFault()); indicators(true);
  out.latchFault(false); mockMillis+=250; assert(out.serviceFault()); indicators(false);
  mockMillis+=250; assert(out.serviceFault()); out.serviceStatus(); indicators(true);
  mockMillis+=250; assert(out.serviceFault()); out.serviceStatus(); indicators(false);
  // A separate fresh object latches a solid fault indefinitely.
  OutputController solid; solid.begin(); solid.latchFault(false); mockMillis+=10000;
  assert(solid.serviceFault()); assertOff(); indicators(true); solid.setOutput(true); assertOff();
  assert(Serial.output.empty());
  std::cout<<"Isolated OutputController startup, logical/follower mapping, blocking startup blinks, timed communication errors, PWM sampling, fault inhibition and rollover passed\n";
}
