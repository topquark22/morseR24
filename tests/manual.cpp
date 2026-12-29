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
#include <vector>
#include <string>

SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs,pinWrites;
std::vector<uint32_t> delays;
static void beginManual() {manualControl.begin();}
static bool pressed() {return manualControl.keyPressed();}
static void run() {manualControl.runKeyMode();}
using C=Configuration;
using Role=C::Role;
using Packet=RF24::Packet;
static std::vector<int> levels;
static size_t nextLevel;
static unsigned levelMs;
static size_t nCases=0;
static std::vector<int> changes;
static void hook() {
  assert(nextLevel<levels.size()&&delays.empty());
  // The initial level is sampled immediately; subsequent changes require
  // five milliseconds of stable input, with no deliberate polling delay.
  const bool settled=nextLevel==0||levelMs>=5;
  const int expected=settled?levels[nextLevel]:levels[nextLevel-1];
  assert(outputController.logicalSignal()==(expected==LOW));
  assert(pinWrites[C::PIN_OUT_]==expected);
  assert(pinWrites[C::PIN_OUT2]==(outputController.logicalSignal()&&messageStore.followerEnabled()));
  if(settled) {
    levelMs=0;
    if(++nextLevel==levels.size()) {
      Serial.rx.push_back('x');
      serialAvailableHook=nullptr;
    } else pinInputs[C::PIN_BUTTON_]=levels[nextLevel];
  } else ++levelMs;
  ++mockMillis;
}
static void field(int offset,uint32_t value) {
  for(int i=0;i<4;i++) EEPROM.data[offset+i]=(value>>(8*i))&255;
}
static void fixture(Role role,bool follower) {
  pinInputs.fill(HIGH);
  selectConfiguration(role!=Role::STANDALONE,role!=Role::SLAVE);
  EEPROM.data.fill(0xA5); EEPROM.data[0]='E'; EEPROM.data[1]=0;
  field(240,100);field(244,3000);field(248,follower);
  bool initialized;assert(messageStore.begin(initialized)==nullptr&&!initialized);
  outputController.setErrorIndicator(false);outputController.setFollower(follower); outputController.setOutput(false);
  playbackEngine.setEnabled(true);
  Serial.output.clear();Serial.rx.clear();delays.clear();gpioEvents.clear();gpioReads.clear();phases.clear();
  radio.tx.clear();radio.rx.clear();EEPROM.clearLog();
  serialAvailableHook=nullptr;radioWriteHook=nullptr;
}
static void checkKeySequence(Role role,bool follower,std::vector<int> sequence) {
  fixture(role,follower); auto before=EEPROM.data;
  // A queued receive is deliberately untouched by the legacy blocking key loop.
  radio.rx.push_back(Packet{});
  auto avail=radio.availabilityChecks,reads=radio.reads;
  levels=sequence;nextLevel=0;levelMs=0;mockMillis=UINT32_MAX-2;pinInputs[C::PIN_BUTTON_]=levels[0];
  serialAvailableHook=hook;
  // Outgoing manual state must be reflected on the physical output first.
  radioWriteHook=[]{
    assert(pinWrites[C::PIN_OUT_]==pinInputs[C::PIN_BUTTON_]);
    assert(EEPROM.updates.empty());
  };
  run();radioWriteHook=nullptr;
  assert(nextLevel==sequence.size()&&Serial.rx.size()==1&&Serial.rx[0]=='x');
  assert(Serial.output=="Manual mode\nExiting manual mode\n"&&playbackEngine.enabled());
  assert(EEPROM.updates.empty()&&EEPROM.data==before);
  assert(radio.rx.size()==1&&radio.availabilityChecks==avail&&radio.reads==reads);
  changes.clear(); int prior=-1;
  for(int level:sequence) if(level!=prior){changes.push_back(level==LOW);prior=level;}
  if(role==Role::MASTER) {
    assert(radio.tx.size()==changes.size());
    for(size_t i=0;i<changes.size();i++) {
      auto packet=radio.tx[i]; assert(packet[0]==RadioTransport::TOKEN_MANUAL&&packet[1]==0&&packet[2]==0&&packet[3]==0&&packet[4]==changes[i]);
    }
  } else assert(radio.tx.empty());
  size_t writes=0;
  for(auto e:gpioEvents) if(std::get<1>(e)==C::PIN_OUT_) writes++;
  assert(writes==changes.size());
  assert(outputController.logicalSignal()==(sequence.back()==LOW));
  assert(gpioReads.size()==2+6*(sequence.size()-1));
  for(int p:gpioReads) assert(p==C::PIN_BUTTON_);
  assert(delays.empty());
  ++nCases;
}
static unsigned bounceTicks;
static void bounceHook() {
  assert(!outputController.logicalSignal()&&delays.empty());
  if(bounceTicks==0) pinInputs[C::PIN_BUTTON_]=LOW;
  if(bounceTicks==2) pinInputs[C::PIN_BUTTON_]=HIGH;
  if(bounceTicks++==8) {
    Serial.rx.push_back('x');
    serialAvailableHook=nullptr;
  }
  ++mockMillis;
}
static void rejectBounce() {
  fixture(Role::MASTER,true);
  bounceTicks=0;mockMillis=UINT32_MAX-1;
  serialAvailableHook=bounceHook;
  run();
  assert(!outputController.logicalSignal()&&delays.empty());
  assert(radio.tx.size()==1&&radio.tx[0][4]==0);
  assert(Serial.rx.size()==1&&EEPROM.updates.empty());
  ++nCases;
}
static void command(const std::string& text) {
  for(char c:text) Serial.rx.push_back(c);
  Serial.rx.push_back('\n');
  application.service();
}
static void checkCommands(Role role) {
  fixture(role,true); auto before=EEPROM.data;
  command("^1"); assert(outputController.logicalSignal()&&!playbackEngine.enabled());
  command("^1"); assert(outputController.logicalSignal()&&!playbackEngine.enabled());
  command("^0"); assert(!outputController.logicalSignal()&&!playbackEngine.enabled());
  assert(EEPROM.data==before&&EEPROM.updates.empty());
  if(role==Role::MASTER) {
    assert(radio.tx.size()==3);
    for(int i=0;i<3;i++) assert(radio.tx[i][0]==RadioTransport::TOKEN_MANUAL&&radio.tx[i][4]==(i<2));
  } else assert(radio.tx.empty());
  radio.tx.clear(); command("^");
  assert(playbackEngine.enabled()&&!outputController.logicalSignal());
  if(role==Role::MASTER) {
    assert(radio.tx.size()==2);
    for(auto p:radio.tx) assert(p[0]==RadioTransport::TOKEN_MESSAGE);
  }else assert(radio.tx.empty());
  ++nCases;
}
static void remote() {
  fixture(Role::SLAVE,true); auto before=EEPROM.data;
  for(unsigned v:{1U,1U,2U,256U,0U}) {
    auto old=outputController.logicalSignal();
    Packet p{};p[0]=RadioTransport::TOKEN_MANUAL;
    p[3]=(v>>8)&255; p[4]=v&255; radio.rx.push_back(p);
    application.service();
    assert(radio.tx.empty()&&radio.rx.empty()&&!playbackEngine.enabled());
    assert(outputController.logicalSignal()==(v<=1?bool(v):old));
    assert(EEPROM.data==before&&EEPROM.updates.empty());
  }
  ++nCases;
}
static void legacyNesting() {
  fixture(Role::MASTER,true);
  pinInputs[C::PIN_BUTTON_]=LOW;
  serialAvailableHook=[]{
    if(outputController.logicalSignal()) {
      Serial.rx={'^','0','\n'};
      serialAvailableHook=nullptr;
    }
  };
  playbackEngine.playMessage();
  // Legacy behavior, intentionally deferred: a serial OFF command waits through P
  // when the nested keying loop exits with the last signal state ON.
  assert(delays==std::vector<uint32_t>({3000}));
  assert(outputController.logicalSignal()&&Serial.rx.size()==3);
  pinInputs[C::PIN_BUTTON_]=HIGH;
  application.service(); assert(Serial.rx.empty()&&!outputController.logicalSignal()&&!playbackEngine.enabled());
  ++nCases;

  fixture(Role::SLAVE,false); playbackEngine.setEnabled(false);pinInputs[C::PIN_BUTTON_]=LOW;
  application.service();assert(gpioReads.empty()&&!outputController.logicalSignal());
  playbackEngine.setEnabled(true); messageStore.clearMessage();
  application.service();assert(gpioReads.empty()&&!outputController.logicalSignal());
  ++nCases;
}
int main() {
  pinWrites.fill(LOW);pinInputs.fill(HIGH);adcRaw=1023;
  outputController.begin();
#ifdef _MORSER24_USE_PWM
  outputController.initPWM();
#endif
  gpioEvents.clear();beginManual();
  assert((gpioEvents==std::vector<std::tuple<char,int,int>>({{'M',C::PIN_BUTTON_,INPUT_PULLUP}})));
  pinInputs[C::PIN_BUTTON_]=LOW;assert(pressed());pinInputs[C::PIN_BUTTON_]=HIGH;assert(!pressed());
  // Exhaustive debounced key patterns, with immediate serial exit after the last stable level.
  for(Role role:{Role::MASTER,Role::STANDALONE,Role::SLAVE})for(bool follower:{false,true}) {
    for(unsigned len=1;len<=6;len++) for(unsigned mask=0;mask<(1U<<len);mask++) {
      std::vector<int> seq;
      for(unsigned i=0;i<len;i++)seq.push_back((mask>>i)&1?LOW:HIGH);
      checkKeySequence(role,follower,seq);
    }
  }
  rejectBounce();checkCommands(Role::MASTER);checkCommands(Role::STANDALONE);remote();legacyNesting();
  std::cout<<nCases<<" debounced key, serial and remote manual cases passed (including legacy deferred quirks)\n";
}
