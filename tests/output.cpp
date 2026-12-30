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
  mockMillis=UINT32_MAX-5; adcRaw=0; out.initPWM();
#endif
  out.setOutput(true);
  assert(out.logicalSignal() && pinWrites[C::PIN_OUT_]==LOW && pinWrites[C::PIN_OUT2]==HIGH);
#ifdef _MORSER24_USE_PWM
  assert(pinWrites[C::PIN_OUT]==LOW);
#else
  assert(pinWrites[C::PIN_OUT]==HIGH);
#endif
  int reads=adcReads; adcRaw=1023; gpioEvents.clear();
#ifdef _MORSER24_USE_PWM
  // Sample on the 10 ms deadline across rollover, not on logical edges.
  mockMillis+=9; out.servicePWM();
  assert(gpioEvents.empty()&&adcReads==reads&&out.getPWM()==0);
  ++mockMillis; out.servicePWM();
  assert((gpioEvents==std::vector<std::tuple<char,int,int>>{
    {'R',C::PIN_PWM,1023},{'A',C::PIN_OUT,255}}));
  assert(adcReads==reads+1&&out.logicalSignal()&&pinWrites[C::PIN_OUT_]==LOW&&pinWrites[C::PIN_OUT2]==HIGH);
  // An overdue timer samples only once; even with a held ON, an unchanged duty causes no write.
  reads=adcReads; gpioEvents.clear(); mockMillis+=1000; out.servicePWM(); out.servicePWM();
  assert((gpioEvents==std::vector<std::tuple<char,int,int>>{{'R',C::PIN_PWM,1023}}));
  assert(adcReads==reads+1&&out.getPWM()==255);
  // While OFF, sample and cache but never assert D5. The next ON uses the cached duty.
  out.setOutput(false); assertOff(); indicators(false); adcRaw=512;
  gpioEvents.clear(); mockMillis+=10; out.servicePWM();
  assert((gpioEvents==std::vector<std::tuple<char,int,int>>{{'R',C::PIN_PWM,512}}));
  assert(out.getPWM()==128); assertOff();
  reads=adcReads; out.setOutput(true); assert(adcReads==reads&&pinWrites[C::PIN_OUT]==128);
  adcRaw=515; gpioEvents.clear(); mockMillis+=10; out.servicePWM();
  assert((gpioEvents==std::vector<std::tuple<char,int,int>>{{'R',C::PIN_PWM,515}}));
  assert(out.getPWM()==128&&pinWrites[C::PIN_OUT]==128);
  adcRaw=2; gpioEvents.clear(); mockMillis+=10; out.servicePWM();
  assert((gpioEvents==std::vector<std::tuple<char,int,int>>{
    {'R',C::PIN_PWM,2},{'A',C::PIN_OUT,0}}));
  assert(out.logicalSignal()&&pinWrites[C::PIN_OUT_]==LOW&&pinWrites[C::PIN_OUT2]==HIGH);
  adcRaw=1021; mockMillis+=10; out.servicePWM();
  assert(out.getPWM()==255&&pinWrites[C::PIN_OUT]==255);
#endif
  reads=adcReads; mockMillis+=1000; gpioEvents.clear();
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
#ifdef _MORSER24_USE_PWM
  gpioEvents.clear(); out.servicePWM(); assert(adcReads==reads&&gpioEvents.empty()); assertOff();
#endif
  mockMillis+=250; assert(out.serviceFault()); indicators(true);
  out.latchFault(false); mockMillis+=250; assert(out.serviceFault()); indicators(false);
  mockMillis+=250; assert(out.serviceFault()); out.serviceStatus(); indicators(true);
  mockMillis+=250; assert(out.serviceFault()); out.serviceStatus(); indicators(false);
  // A separate fresh object latches a solid fault indefinitely.
  OutputController solid; solid.begin(); solid.latchFault(false); mockMillis+=10000;
  assert(solid.serviceFault()); assertOff(); indicators(true); solid.setOutput(true); assertOff();
  assert(Serial.output.empty());
  std::cout<<"Isolated OutputController startup, logical/follower mapping, blocking startup blinks, timed communication errors, periodic live PWM, fault inhibition and rollover passed\n";
}
