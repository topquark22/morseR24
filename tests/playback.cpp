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
using C=Configuration;
using Role=C::Role;
using Packet=RF24::Packet;
static bool enabled(){return playbackEngine.enabled();}
static void enable(bool value){playbackEngine.setEnabled(value);}
static void play(){playbackEngine.playMessage();}
static void prepareResume(){playbackEngine.prepareResume();}
static unsigned cases=0;
static void clearTrace() {
  delays.clear(); phases.clear(); gpioEvents.clear(); gpioReads.clear();
  Serial.output.clear(); Serial.rx.clear(); radio.tx.clear();radio.rx.clear();
  EEPROM.clearLog(); serialAvailableHook=nullptr;radioWriteHook=nullptr;
}
static void field(int offset,uint32_t value) {
  for(int i=0;i<4;i++) EEPROM.data[offset+i]=(value>>(8*i))&255;
}
static void fixture(Role role,std::string message,bool follower=false,uint32_t dot=100,uint32_t pause=3000) {
  pinInputs.fill(HIGH);selectConfiguration(role!=Role::STANDALONE,role!=Role::SLAVE);
  EEPROM.data.fill(0xA5);for(size_t i=0;i<message.size();i++) EEPROM.data[i]=message[i];
  if(message.size()<MessageStore::MESSAGE_SIZE) EEPROM.data[message.size()]=0;
  field(240,dot);field(244,pause);field(248,follower);
  bool initialized;assert(messageStore.begin(initialized)==nullptr&&!initialized);
  outputController.setErrorIndicator(false);outputController.setFollower(follower);outputController.setOutput(false);
  enable(true);clearTrace();
}
static void quiet() {
  assert(delays.empty()&&phases.empty()&&gpioEvents.empty()&&gpioReads.empty()&&Serial.output.empty());
  assert(EEPROM.updates.empty()&&radio.tx.empty());
}
static void inactive(Role role,bool follower) {
  for(std::string message:{"","E","$0"})for(bool state:{false,true}) {
    fixture(role,message,follower);
    enable(false); outputController.setOutput(state);clearTrace();
    const auto avail=radio.availabilityChecks; Serial.rx.push_back('x');radio.rx.push_back(Packet{});
    play();quiet();assert(outputController.logicalSignal()==state&&!enabled());
    assert(radio.availabilityChecks==avail&&radio.rx.size()==1&&Serial.rx.size()==1);
    if(message.empty()) {
      enable(true); play(); quiet();assert(outputController.logicalSignal()==state&&enabled());
      assert(radio.availabilityChecks==avail&&radio.rx.size()==1&&Serial.rx.size()==1);
    }
    ++cases;
  }
}
static void repeat(Role role,bool follower) {
  fixture(role,"E$5_ E",follower);
  auto before=EEPROM.data;
  play();assert(enabled()&&!outputController.logicalSignal());
  const auto d=delays;
  const auto p=phases;const auto g=gpioEvents;
  assert(Serial.output=="E$5_ E\n"&&delays.back()==3000&&EEPROM.data==before);
  clearTrace();play();
  assert(delays==d&&phases==p&&gpioEvents==g&&Serial.output=="E$5_ E\n");
  assert(radio.tx.empty()&&EEPROM.updates.empty()&&EEPROM.data==before);
  // A new playback pass always starts in Morse, not the last mode.
  fixture(role,"E$",follower);play();clearTrace();play();
  assert((delays==std::vector<uint32_t>{100,300,3000})&&Serial.output=="E$\n");
  ++cases;
}
static unsigned check,cut;
static void interrupt() {if(++check==cut) Serial.rx.push_back('x');}
static void serialAbort(Role role) {
  // Check interruption before every character (including modifiers and gaps)
  // and restart from the beginning without consuming the serial byte.
  std::string message="E$0_ E%a";
  for(unsigned i=1;i<=message.size();i++) {
    fixture(role,message);play();auto full=delays;auto output=Serial.output;
    clearTrace();check=0;cut=i;serialAvailableHook=interrupt;
    play();serialAvailableHook=nullptr;
    assert(enabled()&&!outputController.logicalSignal());
    assert(check==cut&&Serial.rx.size()==1&&Serial.rx[0]=='x');
    assert(Serial.output==message.substr(0,i-1)+"\n"&&delays.back()==3000);
    assert(EEPROM.updates.empty()&&radio.tx.empty());
    clearTrace();play();assert(delays==full&&Serial.output==output);
    ++cases;
  }
}
static void roleInterruption(Role role) {
  fixture(role,"EE");
  const auto reads=radio.reads; const auto avail=radio.availabilityChecks;
  // Masters ignore incoming radio; slaves ignore serial except during keying.
  if(role==Role::SLAVE) Serial.rx.push_back('x'); else radio.rx.push_back(Packet{});
  play();
  assert((delays==std::vector<uint32_t>{100,300,100,300,3000})&&Serial.output=="EE\n");
  assert(radio.reads==reads);
  assert(radio.availabilityChecks-avail==(role==Role::SLAVE?2:0));
  assert((role==Role::SLAVE?Serial.rx.size():radio.rx.size())==1);
  clearTrace();if(role==Role::SLAVE) radio.rx.push_back(Packet{});else Serial.rx.push_back('x');
  play();
  assert((delays==std::vector<uint32_t>{3000})&&Serial.output=="\n"&&enabled());
  if(role==Role::SLAVE) {
    assert(radio.reads==reads+1&&radio.rx.empty());
    enable(false);application.service(); // dispatch the cached invalid packet once
    assert(radio.reads==reads+1&&Serial.output.find("Invalid packet received")!=std::string::npos);
    outputController.setErrorIndicator(false);enable(true);
  } else assert(radio.reads==reads&&Serial.rx.size()==1);
  assert(!outputController.logicalSignal());clearTrace();play();
  assert(Serial.output=="EE\n");
  ++cases;
}
static void resume(Role role,bool follower) {
  for(bool wasEnabled:{false,true})for(bool wasOn:{false,true})for(uint32_t dot:{1U,100U,UINT32_MAX/12}) {
    fixture(role,"E",follower,dot,UINT32_MAX); enable(wasEnabled);outputController.setOutput(wasOn);clearTrace();
    auto before=EEPROM.data;prepareResume();
    assert(enabled()==wasEnabled&&!outputController.logicalSignal());
    assert((delays==std::vector<uint32_t>{6*dot})&&Serial.output.empty());
    assert(!std::get<0>(phases[0])&&radio.tx.empty()&&EEPROM.updates.empty()&&EEPROM.data==before);
    assert(pinWrites[C::PIN_OUT_]==HIGH&&pinWrites[C::PIN_OUT2]==LOW);
    ++cases;
  }
}
static void resumeCommand(Role role) {
  fixture(role,"E",true);enable(false);outputController.setOutput(true);clearTrace();
  radioWriteHook=[] {
    assert(!outputController.logicalSignal());
    assert(std::find(delays.begin(),delays.end(),600)!=delays.end());
  };
  Serial.rx={'^','\n'};application.service();radioWriteHook=nullptr;
  assert(enabled()&&!outputController.logicalSignal()&&EEPROM.updates.empty());
  assert(delays.size()==(role==Role::MASTER?2:1)&&delays[0]==600);
  if(role==Role::MASTER) {
    assert(delays[1]==100&&radio.tx.size()==2);
    for(auto p:radio.tx) assert(p[0]==RadioTransport::TOKEN_MESSAGE);
  } else assert(radio.tx.empty());
  ++cases;
}

static Role targetRole;
static std::string injected;
static unsigned followerValue;
static bool invalidFollower;
static void followerInjection() {
  if(++check!=cut) return;
  if(targetRole==Role::SLAVE) {
    Packet p{};p[0]=RadioTransport::TOKEN_FOLLOWER;p[4]=invalidFollower?2:followerValue;radio.rx.push_back(p);
  } else {
    for(char c:injected) Serial.rx.push_back(c);
  }
}
static void followerDuringPlayback(Role role) {
  const std::string message="E$5_ E%a";
  const unsigned commandCount=role==Role::SLAVE?2:4;
  for(bool initial:{false,true})for(unsigned command=0;command<commandCount;command++)for(unsigned at=1;at<=message.size();at++) {
    const bool invalid=command!=0;
    fixture(role,message,initial);
    play();const auto baseline=delays;const auto originalPhases=phases;
    clearTrace();const auto before=EEPROM.data;
    targetRole=role;followerValue=!initial;invalidFollower=invalid;
    injected=initial?">0\r\n":">1\r\n";
    if(command==1) injected=">2\r\n";
    if(command==2) injected=">"+std::string(63,'X')+"\r\n";
    if(command==3) injected=std::string(">1\0\r\n",5);
    check=0;cut=at;
    if(role==Role::SLAVE) radioAvailableHook=followerInjection;
    else serialAvailableHook=followerInjection;
    play();
    radioAvailableHook=nullptr;serialAvailableHook=nullptr;
    assert(delays==baseline&&enabled()&&!outputController.logicalSignal());
    assert(phases.size()==originalPhases.size());
    for(size_t i=0;i<phases.size();i++) assert(std::get<0>(phases[i])==std::get<0>(originalPhases[i]));
    assert(messageStore.followerEnabled()==(invalid?initial:!initial));
    for(size_t i=0;i<before.size();i++) if(i!=248) assert(EEPROM.data[i]==before[i]);
    assert(EEPROM.updates.size()==(invalid?0:4));
    assert(Serial.rx.empty()&&radio.rx.empty());
    if(role==Role::MASTER&&!invalid) assert(radio.tx.size()==1&&radio.tx[0][0]==RadioTransport::TOKEN_FOLLOWER&&radio.tx[0][4]==!initial);
    else assert(radio.tx.empty());
    std::string diagnostic;
    if(role==Role::SLAVE) {
      if(invalid) diagnostic="\nInvalid follower packet value\n";
    } else if(command>=2) {
      diagnostic="\n-- Invalid command line\n";
    } else if(invalid) {
      diagnostic="\n-- Invalid secondary output control command\n";
    } else {
      diagnostic=initial?"\n-- Disabling secondary output\n":"\n-- Enabling secondary output\n";
    }
    auto expected=message;expected.insert(at-1,diagnostic);
    assert(Serial.output==expected+"\n");
    ++cases;
  }
}
static void mixedFollowerAndInterrupt(Role role) {
  fixture(role,"EEE");
  if(role==Role::SLAVE) {
    Packet follow{};follow[0]=RadioTransport::TOKEN_FOLLOWER;follow[4]=1;
    Packet manual{};manual[0]=RadioTransport::TOKEN_MANUAL;manual[4]=1;
    radio.rx={follow,manual,follow};
  } else {
    Serial.rx={'>','1','\n','^','1','\n','>','0','\n'};
  }
  play();
  assert(messageStore.followerEnabled()&&enabled()&&delays==std::vector<uint32_t>{3000});
  if(role==Role::SLAVE) {
    assert(radio.rx.size()==1&&radio.rx.front()[0]==RadioTransport::TOKEN_FOLLOWER);
    const auto reads=radio.reads;
    application.service();
    assert(radio.reads==reads&&radio.rx.size()==1&&!enabled()&&outputController.logicalSignal());
    application.service();
    assert(radio.reads==reads+1&&radio.rx.empty()&&!enabled()&&outputController.logicalSignal());
  } else {
    assert(Serial.rx.front()=='^');
    application.service();assert(!enabled()&&outputController.logicalSignal());
    application.service();assert(!enabled()&&outputController.logicalSignal()&&!messageStore.followerEnabled());
  }
  ++cases;
}

int main() {
  assert(enabled());
  pinInputs.fill(HIGH);pinWrites.fill(LOW);adcRaw=1023;
  outputController.begin();manualControl.begin();
#ifdef _MORSER24_USE_PWM
  outputController.initPWM();
#endif
  static_assert(sizeof(PlaybackEngine)==sizeof(bool),"Blocking playback must not add a persistent cursor");
  for(Role role:{Role::MASTER,Role::STANDALONE,Role::SLAVE}) {
    for(bool follower:{false,true}) {inactive(role,follower);repeat(role,follower);resume(role,follower);}
    roleInterruption(role);
    followerDuringPlayback(role);
    mixedFollowerAndInterrupt(role);
    if(role!=Role::SLAVE){serialAbort(role);resumeCommand(role);}
  }
  std::cout<<cases<<" playback enable/disable, restart, interruption, and resume cases passed\n";
}
