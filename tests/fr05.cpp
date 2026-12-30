#include <cassert>
#include <iostream>
#include <cstring>
#include <limits>
#include <sys/wait.h>
#include <unistd.h>
#include "Application.h"
#include "Configuration.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "ManualControl.h"
#include "PlaybackEngine.h"
#include "SerialConsole.h"
#include "RadioTransport.h"
#define radio (*mockRadio)
#include "test_helpers.h"
#include "playback_clock.h"
#include "EEPROM.h"
SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs, pinWrites;
std::vector<uint32_t> delays;
void setup();

static void setField(int offset, uint32_t v) {
  for(int i=0;i<4;i++) EEPROM.data[configuration.msgBankAddr()+offset+i]=(v>>(8*i))&0xff;
}
static uint32_t getField(int offset) {
  uint32_t n=0;
  for(int i=0;i<4;i++) n|=(uint32_t)EEPROM.data[configuration.msgBankAddr()+offset+i]<<(8*i);
  return n;
}
static void resetTiming(uint32_t dot, uint32_t pause) {
  selectConfiguration(true,true);
  playbackEngine.setEnabled(false);
  EEPROM.data.fill(0xA5); EEPROM.data[0]=0;
  setField(MessageStore::OFFSET_ADDR_SPEED,dot);
  setField(MessageStore::OFFSET_ADDR_PAUSE,pause);
  EEPROM.clearLog();
  setField(MessageStore::OFFSET_ADDR_FOLLOW,0);
  bool initialized; assert(messageStore.begin(initialized)==nullptr && !initialized);
  EEPROM.clearLog();
  radio.tx.clear(); radio.rx.clear();
  Serial.rx.clear(); Serial.output.clear();
  delays.clear();
}

static void command(std::string s, bool accepted, uint32_t dot=100, uint32_t pause=3000, uint32_t newValue=0) {
  resetTiming(dot,pause);
  auto old=EEPROM.data;
  for(unsigned char ch:s) Serial.rx.push_back(ch);
  Serial.rx.push_back('\r'); Serial.rx.push_back('\n');
  do { application.service(); } while (serialConsole.available());
  bool speed=s[1]=='s';
  assert(!serialConsole.available() && Serial.rx.empty());
  assert(!playbackEngine.enabled());
  if(!accepted) {
    assert(messageStore.dotDuration()==dot && messageStore.pauseDuration()==pause && messageStore.dashDuration()==3*dot && messageStore.spaceDuration()==6*dot);
    assert(EEPROM.updates.empty() && EEPROM.data==old);
    assert(radio.tx.empty());
  } else {
    assert(messageStore.dotDuration()==(speed?newValue:dot) && messageStore.pauseDuration()==(speed?pause:newValue));
    assert(messageStore.dashDuration()==3*messageStore.dotDuration() && messageStore.spaceDuration()==6*messageStore.dotDuration());
    int offset=speed?MessageStore::OFFSET_ADDR_SPEED:MessageStore::OFFSET_ADDR_PAUSE;
    assert(EEPROM.updates.size()==4 && getField(offset)==newValue);
    for(int i=0;i<1024;i++) if(i<offset||i>=offset+4) assert(EEPROM.data[i]==old[i]);
    assert(radio.tx.size()==1&&packetType(radio.tx[0])==(speed?Type::SPEED:Type::PAUSE)&&controlValue(radio.tx[0])==newValue);
  }
}
static void receive(Type token, uint32_t value, bool accepted, uint32_t dot=100, uint32_t pause=3000) {
  resetTiming(dot,pause); selectConfiguration(true,false);
  auto old=EEPROM.data;
  auto p=radioControl(token,value);
  radio.rx.push_back(p); application.service();
  bool speed=token==Type::SPEED;
  assert(radio.tx.empty() && radio.rx.empty() && !playbackEngine.enabled());
  if(!accepted) {
    assert(messageStore.dotDuration()==dot && messageStore.pauseDuration()==pause && messageStore.dashDuration()==3*dot && messageStore.spaceDuration()==6*dot);
    assert(EEPROM.updates.empty() && EEPROM.data==old);
  } else {
    assert(messageStore.dotDuration()==(speed?value:dot) && messageStore.pauseDuration()==(speed?pause:value));
    int offset=speed?MessageStore::OFFSET_ADDR_SPEED:MessageStore::OFFSET_ADDR_PAUSE;
    assert(EEPROM.updates.size()==4 && getField(offset)==value);
    for(int i=0;i<1024;i++) if(i<offset||i>=offset+4) assert(EEPROM.data[i]==old[i]);
  }
}
static std::array<uint8_t,1024> faultContents;
static const char* expectedDiagnostic;
static void checkFault() {
  assert(EEPROM.data==faultContents&&EEPROM.updates.empty());
  assert(radio.starts==0);
  assert(pinWrites[Configuration::PIN_OUT]==LOW&&pinWrites[Configuration::PIN_OUT_]==HIGH&&pinWrites[Configuration::PIN_RED]==HIGH);
  assert(Serial.output.find(expectedDiagnostic)!=std::string::npos);
}
static void invalidStored(uint32_t dot, uint32_t pause, const char* diagnostic) {
  pid_t pid=fork();
  assert(pid>=0);
  if(pid==0) {
    selectConfiguration(true,true); EEPROM.data.fill(0xA5); EEPROM.data[0]=0;
    setField(MessageStore::OFFSET_ADDR_SPEED,dot); setField(MessageStore::OFFSET_ADDR_PAUSE,pause);
    faultContents=EEPROM.data; EEPROM.clearLog();
    Serial.output.clear(); radio.starts=0; pinInputs.fill(HIGH);
    pinInputs[Configuration::PIN_ID1]=HIGH; pinInputs[Configuration::PIN_ID2]=HIGH;
    pinWrites.fill(-1); expectedDiagnostic=diagnostic;
    std::atexit(checkFault);
    setup();
    std::_Exit(99);
  }
  int status; assert(waitpid(pid,&status,0)==pid);
  assert(WIFEXITED(status)&&WEXITSTATUS(status)==1);
}
int main() {
  pinInputs.fill(HIGH);
  const uint32_t maxDot=UINT32_MAX/12;
  // Lexical and arithmetic boundaries.
  for(auto n:{"", "0", "00000", "+1", "-1", "1.0", " 1", "1 ", "1x", "4294967296", "4294967396", "18446744073709551616", "99999999999999999999999999999999999999999999999"}) {
    command(std::string("*s")+n,false); command(std::string("*p")+n,false);
  }
  command(std::string("*s1\0x",5),false);
  command("*S100",false);
  command("*s1",true,100,3000,1);
  command("*s000300",true,100,3000,300);
  command("*s301",true,100,3000,301);
  command("*s300",true,100,1000,300);
  command("*s4294967295",false);
  command("*s"+std::to_string(maxDot),true,100,1,maxDot);
  command("*s"+std::to_string(maxDot+1),false);
  command("*p1000",true,100,3000,1000);
  command("*p999",true,100,3000,999);
  command("*p1",true,maxDot,3000,1);
  command("*p86400000",true,100,3000,86400000);
  command("*p86400001",true,100,3000,86400001);
  command("*p4294967295",true,100,3000,UINT32_MAX);
  command("*s8640000",true,100,86400000,8640000);
  command("*s8640001",true,100,86400000,8640001);
  command("*s100",true,100,3000,100);
  command("*p3000",true,100,3000,3000);
  command("*s"+std::string(60,'0')+"1",true,100,3000,1);
  command("*s"+std::string(60,'0')+"12",false);
  command("*p"+std::string(60,'0')+"1^1",false);
  command("*p86400000",true,100,UINT32_MAX,86400000);
  command("*s1",true,100,UINT32_MAX,1);
  command("*s1",true,maxDot,3000,1);
  receive(Type::SPEED,300,true);
  receive(Type::SPEED,301,true);
  receive(Type::SPEED,300,true,100,1000);
  receive(Type::SPEED,maxDot,true,100,1);
  receive(Type::SPEED,maxDot+1,false);
  receive(Type::SPEED,0,false);
  receive(Type::SPEED,UINT32_MAX,false);
  receive(Type::SPEED,8640000,true,100,86400000);
  receive(Type::SPEED,8640001,true,100,86400000);
  receive(Type::SPEED,1,true,100,UINT32_MAX);
  receive(Type::PAUSE,1000,true);
  receive(Type::PAUSE,999,true);
  receive(Type::PAUSE,1,true,maxDot,3000);
  receive(Type::PAUSE,0,false);
  receive(Type::PAUSE,86400000,true);
  receive(Type::PAUSE,86400001,true);
  receive(Type::PAUSE,UINT32_MAX,true);
  // Full representable legacy timing values load without rewriting.
  for(uint32_t d:{1U,100U,32768U,maxDot}) for(uint32_t p:{1U,9U,86400001U,UINT32_MAX}) {
    resetTiming(d,p);
    assert(messageStore.dotDuration()==d && messageStore.dashDuration()==3*d&&messageStore.spaceDuration()==6*d&&messageStore.pauseDuration()==p);
    assert(EEPROM.updates.empty());
  }
  auto play=[](std::string data) {
    playbackEngine.setEnabled(false);
    messageStore.beginStaging(MessageStore::Stage::RADIO);
    assert(messageStore.appendStaged(reinterpret_cast<const byte*>(data.data()),data.size()));
    assert(messageStore.commitStaged());
    playbackEngine.setEnabled(true); outputController.setOutput(false); delays.clear(); phases.clear(); collectPlaybackCycle(); assert(delays.empty());
  };
  resetTiming(maxDot,UINT32_MAX);
  play("ET%A1 ");
  auto timeline=[] {
    std::vector<std::pair<bool,uint64_t>> result;
    for (auto phase:phases) {
      const bool on=std::get<0>(phase);
      const auto ms=std::get<2>(phase);
      if (!result.empty()&&result.back().first==on) result.back().second+=ms;
      else result.emplace_back(on,ms);
    }
    return result;
  };
  const uint64_t t=maxDot;
  assert((timeline()==std::vector<std::pair<bool,uint64_t>>{{true,t},{false,3*t},{true,3*t},{false,3*t},{true,t},{false,4*t},{true,t},{false,19*t+UINT32_MAX}}));
  resetTiming(8640000,86400000);
  play("E");
  assert((timeline()==std::vector<std::pair<bool,uint64_t>>{{true,8640000},{false,25920000ULL+86400000}}));
  // Default initialization is independent of stale/zero globals.
  for(uint8_t bank=0;bank<4;bank++) {
    selectConfiguration(true,true,bank);
    EEPROM.data.fill(0xff); EEPROM.clearLog();
    bool initialized; assert(messageStore.begin(initialized)==nullptr && initialized);
    assert(getField(MessageStore::OFFSET_ADDR_SPEED)==100&&getField(MessageStore::OFFSET_ADDR_PAUSE)==3000);
    assert(messageStore.dotDuration()==100&&messageStore.pauseDuration()==3000&&messageStore.dashDuration()==300&&messageStore.spaceDuration()==600);
    for(int addr:EEPROM.updates) assert(addr>=configuration.msgBankAddr()&&addr<configuration.msgBankAddr()+Configuration::MSG_BANK_SIZE);
    EEPROM.clearLog(); assert(messageStore.begin(initialized)==nullptr && !initialized); assert(EEPROM.updates.empty());
  }
  std::cout<<"Serial, RF, legacy EEPROM, fault startup, and 32-bit phase timing checks passed\n";
}
