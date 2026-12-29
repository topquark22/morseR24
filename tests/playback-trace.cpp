#include "Application.h"
#include "Configuration.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "ManualControl.h"
#include "PlaybackEngine.h"
#include "SerialConsole.h"
#include "RadioTransport.h"
#define radio (*mockRadio)
#include "EEPROM.h"
#include "test_helpers.h"
#include <cassert>
#include <iostream>
#include <iomanip>
#include <random>
#include <limits>
SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs, pinWrites;
std::vector<uint32_t> delays;

static int interruptAt=-1,checks=0;
static void serialHook() {
  if(++checks==interruptAt) Serial.rx.push_back('x');
}
static void stage(std::string data) {
  messageStore.beginStaging(MessageStore::Stage::RADIO);
  assert(messageStore.appendStaged(reinterpret_cast<const byte*>(data.data()),data.size()));
  assert(messageStore.commitStaged());
}
static void field(int offset,uint32_t v) {
  for(int i=0;i<4;i++) EEPROM.data[offset+i]=(v>>(8*i))&255;
}
static void timing(uint32_t dot,uint32_t pause) {
  EEPROM.data.fill(0xA5); EEPROM.data[0]=0;
  field(240,dot); field(244,pause); field(248,0);
  bool initialized; assert(messageStore.begin(initialized)==nullptr&&!initialized);
  outputController.setFollower(false);
}
static void hexText(const std::string& s) {
  for(unsigned char c:s) std::cout<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(c);
  std::cout<<std::dec<<';';
}
static void capture(const std::string& s,int interrupt=-1,bool manualOn=false) {
  stage(s);
  outputController.setOutput(manualOn);
  playbackEngine.setEnabled(true);
  Serial.output.clear(); Serial.rx.clear(); gpioEvents.clear(); gpioReads.clear(); phases.clear(); delays.clear(); radio.rx.clear();
  EEPROM.clearLog(); radio.tx.clear();
  checks=0; interruptAt=interrupt; serialAvailableHook=interrupt>0?serialHook:nullptr;
  playbackEngine.playMessage(); serialAvailableHook=nullptr;
  assert(EEPROM.updates.empty()&&radio.tx.empty());
  // Keep red status distinguished from ordinary OFF; only coalesce identical levels.
  std::vector<std::tuple<bool,bool,uint64_t>> normalized;
  for(auto phase:phases) {
    bool on,red; uint32_t ms; std::tie(on,red,ms)=phase;
    if(!normalized.empty()&&std::get<0>(normalized.back())==on&&std::get<1>(normalized.back())==red) std::get<2>(normalized.back())+=ms;
    else normalized.emplace_back(on,red,ms);
  }
  hexText(s); hexText(Serial.output);
  for(auto p:normalized) std::cout<<std::get<0>(p)<<','<<std::get<1>(p)<<','<<std::get<2>(p)<<';';
  std::cout<<'|';
  for(auto p:gpioEvents) std::cout<<std::get<0>(p)<<std::get<1>(p)<<','<<std::get<2>(p)<<';';
  std::cout<<'|';
  for(int p:gpioReads) std::cout<<p<<',';
  std::cout<<'|'<<Serial.rx.size()<<'|'<<outputController.logicalSignal()<<'|'<<playbackEngine.enabled()<<'\n';
}
int main() {
  pinInputs.fill(HIGH); pinWrites.fill(LOW); adcRaw=1023;
  selectConfiguration(false,true);
  outputController.begin();
#ifdef _MORSER24_USE_PWM
  outputController.initPWM();
#endif
  timing(100,3000);
  // Exhaustive mode/byte and mixed-mode gap comparison, including high bytes.
  for(char mode:std::string("_$#%")) for(int n=1;n<=255;n++) {
    for(std::string prefix:{std::string(1,mode),std::string("E")+mode,' '+std::string(1,mode)}) {
      capture(prefix+char(n)+" _ E");
    }
  }
  // Stress bounded full-bank input, console wrapping, and mixed-mode streams.
  for(int len=0;len<=240;len++) {
    capture(std::string(len,'E')); capture(std::string(len,'_'));
  }
  std::mt19937 gen(0x4262);
  for(int j=0;j<180;j++) {
    int len=1+gen()%240;
    std::string s="_";
    while(s.size()<size_t(len)) {
      unsigned v=gen()%6;
      if(v==0) s+=" _$#%"[gen()%5];
      else s+=char(1+gen()%255);
    }
    capture(s);
  }
  // Abort before each character, including a modifier, at legacy boundaries.
  for(int n=1;n<=12;n++) capture("E$5 _*%h#0",n);
  capture(" ",-1,true); capture("$#%",-1,true); capture("?",-1,true);
  // Receiver interruption also remains at the existing character boundary.
  selectConfiguration(true,false);
  capture("E"); radio.rx.push_back(RF24::Packet{}); // cleared by capture; explicit check below
  stage("E$5"); Serial.output.clear(); phases.clear(); gpioEvents.clear(); delays.clear(); radio.rx.push_back(RF24::Packet{});
  playbackEngine.playMessage(); assert(Serial.output=="\n" && delays==std::vector<uint32_t>{3000} && radio.rx.size()==1);
  radio.rx.clear();
  playbackEngine.setEnabled(false); application.service(); // dispatch retained packet
  outputController.setErrorIndicator(false);
  selectConfiguration(false,true);
  // Exercise the maximum accepted legacy timing and zero-time modifiers.
  for(uint32_t t:{1U,8640000U,UINT32_MAX/12}) {
    timing(t,UINT32_MAX);
    for(std::string s:{" E  % ","$*f#9%h8?", "E$#%_ E", "%h,1","% "}) capture(s);
  }
}
