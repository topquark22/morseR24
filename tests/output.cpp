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
static void onlyRed() {
  for(auto event:gpioEvents) assert(std::get<1>(event)==C::PIN_RED && std::get<0>(event)=='D');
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
  for(bool master:{false,true}) {
    gpioEvents.clear(); delays.clear(); phases.clear();
    out.blinkRadioStartup(master);
    onlyRed(); assert(out.logicalSignal() && pinWrites[C::PIN_OUT2]==HIGH && pinWrites[C::PIN_RED]==LOW);
    assert(delays==(master?std::vector<uint32_t>{100}:std::vector<uint32_t>{100,100,100}));
    assert(gpioEvents.size()==(master?2:4));
    assert(std::get<1>(phases[0]));
    if(!master) assert(!std::get<1>(phases[1])&&std::get<1>(phases[2]));
  }
  out.setFollower(false); indicators(false); assert(out.logicalSignal());
  out.setErrorIndicator(true); indicators(true); assert(out.logicalSignal());
  // Communication errors retain the existing latched behaviour until the caller clears them.
  mockMillis+=5000; delays.clear(); gpioEvents.clear();
  assert(!out.serviceFault()); indicators(true); assert(delays.empty() && gpioEvents.empty());
  out.setFollower(true); indicators(true);
  out.setErrorIndicator(false);
  assert(pinWrites[C::PIN_RED]==LOW && pinWrites[C::PIN_OUT2]==HIGH);
  out.setOutput(false); assertOff(); indicators(false);
  out.setOutput(true); mockMillis=UINT32_MAX-100; out.latchFault(true); assert(out.faultActive()); assertOff(); indicators(true);
  mockMillis+=249; assert(out.serviceFault()); indicators(true);
  mockMillis+=1; assert(out.serviceFault()); indicators(false);
  reads=adcReads; out.setOutput(true); assertOff(); indicators(false); assert(!out.logicalSignal() && adcReads==reads);
  mockMillis+=250; assert(out.serviceFault()); indicators(true);
  out.latchFault(false); mockMillis+=250; assert(out.serviceFault()); indicators(false);
  // A separate fresh object latches a solid fault indefinitely.
  OutputController solid; solid.begin(); solid.latchFault(false); mockMillis+=10000;
  assert(solid.serviceFault()); assertOff(); indicators(true); solid.setOutput(true); assertOff();
  assert(Serial.output.empty());
  std::cout<<"Isolated OutputController startup, logical/follower mapping, blocking startup blinks, legacy status, PWM sampling, fault inhibition and rollover passed\n";
}
