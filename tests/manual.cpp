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
using C=Configuration;
using Role=C::Role;
using Packet=RF24::Packet;
static size_t nCases=0;
static std::vector<int> changes;
static void checkLevel(int level) {
  assert(outputController.logicalSignal()==(level==LOW));
  assert(pinWrites[C::PIN_OUT_]==level);
  assert(pinWrites[C::PIN_OUT2]==(outputController.logicalSignal()&&messageStore.followerEnabled()));
  assert(delays.empty());
}
static void field(int offset,uint32_t value) {
  for(int i=0;i<4;i++) EEPROM.data[offset+i]=(value>>(8*i))&255;
}
static void fixture(Role role,bool follower,bool nonempty=true) {
  radioTransport.cancelReceive();
  pinInputs.fill(HIGH);manualControl.begin();
  application=Application();serialConsole=SerialConsole();
  selectConfiguration(role!=Role::STANDALONE,role!=Role::SLAVE);
  EEPROM.data.fill(0xA5); EEPROM.data[0]=nonempty?'E':0; EEPROM.data[1]=0;
  field(240,100);field(244,3000);field(248,follower);
  bool initialized;assert(messageStore.begin(initialized)==nullptr&&!initialized);
  outputController.setErrorIndicator(false);outputController.setFollower(follower); outputController.setOutput(false);
  playbackEngine.setEnabled(true);
  Serial.output.clear();Serial.rx.clear();delays.clear();gpioEvents.clear();gpioReads.clear();phases.clear();
  radio.tx.clear();radio.rx.clear();EEPROM.clearLog();
  serialAvailableHook=nullptr;radioWriteHook=nullptr;
}
static void checkKeySequence(Role role,bool follower,std::vector<int> sequence) {
  fixture(role,follower,false); auto before=EEPROM.data;
  mockMillis=UINT32_MAX-2;pinInputs[C::PIN_BUTTON_]=LOW;
  // Outgoing manual state must be reflected on the physical output first.
  radioWriteHook=[]{
    assert(pinWrites[C::PIN_OUT_]==pinInputs[C::PIN_BUTTON_]);
    assert(EEPROM.updates.empty());
  };
  application.service();checkLevel(HIGH);
  assert(!application.localKeyActive());
  mockMillis+=4;application.service();checkLevel(HIGH);
  assert(!application.localKeyActive());
  // A queued receive remains untouched from the moment keying takes over.
  radio.rx.push_back(Packet{});
  auto avail=radio.availabilityChecks,reads=radio.reads;
  ++mockMillis;application.service();checkLevel(LOW);
  assert(application.localKeyActive());
  int prior=LOW;
  for(int level:sequence) {
    pinInputs[C::PIN_BUTTON_]=level;
    application.service();checkLevel(prior);
    mockMillis+=4;
    application.service();checkLevel(prior);
    ++mockMillis;
    application.service();checkLevel(level);
    prior=level;
  }
  radioWriteHook=nullptr;
  assert(application.localKeyActive()&&Serial.rx.empty());
  assert(Serial.output=="Manual mode\n"&&!playbackEngine.enabled());
  assert(EEPROM.updates.empty()&&EEPROM.data==before);
  assert(radio.rx.size()==1&&radio.availabilityChecks==avail&&radio.reads==reads);
  changes={1}; prior=LOW;
  for(int level:sequence) if(level!=prior){changes.push_back(level==LOW);prior=level;}
  if(role==Role::MASTER) {
    assert(radio.tx.size()==changes.size());
    for(size_t i=0;i<changes.size();i++) {
      auto packet=radio.tx[i]; assert(packetType(packet)==Type::MANUAL_SET&&controlValue(packet)==changes[i]);
    }
  } else assert(radio.tx.empty());
  size_t writes=0;
  for(auto e:gpioEvents) if(std::get<1>(e)==C::PIN_OUT_) writes++;
  assert(writes==changes.size());
  assert(outputController.logicalSignal()==(sequence.back()==LOW));
  assert(gpioReads.size()==3+3*sequence.size());
  for(int p:gpioReads) assert(p==C::PIN_BUTTON_);
  assert(delays.empty());
  ++nCases;
}
static void rejectBounce() {
  fixture(Role::MASTER,true,false);
  mockMillis=UINT32_MAX-1;pinInputs[C::PIN_BUTTON_]=LOW;
  application.service();checkLevel(HIGH);
  pinInputs[C::PIN_BUTTON_]=HIGH;application.service();checkLevel(HIGH);
  mockMillis+=2;pinInputs[C::PIN_BUTTON_]=LOW;application.service();checkLevel(HIGH);
  mockMillis+=4;application.service();checkLevel(HIGH);
  assert(!application.localKeyActive()&&radio.tx.empty());
  ++mockMillis;application.service();checkLevel(LOW);
  pinInputs[C::PIN_BUTTON_]=HIGH;application.service();checkLevel(LOW);
  mockMillis+=2;pinInputs[C::PIN_BUTTON_]=LOW;application.service();checkLevel(LOW);
  mockMillis+=6;application.service();checkLevel(LOW);
  assert(radio.tx.size()==1&&controlValue(radio.tx[0])==1);
  assert(Serial.rx.empty()&&EEPROM.updates.empty());
  ++nCases;
}
static void key(int level) {
  pinInputs[C::PIN_BUTTON_]=level;
  application.service();mockMillis+=5;application.service();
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
    for(int i=0;i<3;i++) assert(packetType(radio.tx[i])==Type::MANUAL_SET&&controlValue(radio.tx[i])==(i<2));
  } else assert(radio.tx.empty());
  radio.tx.clear(); command("^");
  assert(playbackEngine.enabled()&&!outputController.logicalSignal());
  assert(radio.tx.empty()&&playbackEngine.state()==PlaybackEngine::State::MESSAGE_PAUSE);
  mockMillis+=messageStore.pauseDuration();application.service();
  if(role==Role::MASTER) {
    assert(radio.tx==messagePackets("E"));
  }else assert(radio.tx.empty());
  ++nCases;
}
static void remote() {
  fixture(Role::SLAVE,true); auto before=EEPROM.data;
  for(unsigned v:{1U,1U,2U,256U,0U}) {
    auto old=outputController.logicalSignal();
    radio.rx.push_back(radioControl(Type::MANUAL_SET,v));
    application.service();
    assert(radio.tx.empty()&&radio.rx.empty()&&!playbackEngine.enabled());
    assert(outputController.logicalSignal()==(v<=1?bool(v):old));
    assert(EEPROM.data==before&&EEPROM.updates.empty());
  }
  ++nCases;
}
static unsigned editorChecks;
static size_t editorReads;
static int editorFinalLevel;
static void editorWhileKeying(Role role,int initialLevel,int finalLevel) {
  fixture(role,true);
  key(LOW);checkLevel(LOW);
  if(initialLevel==HIGH) {key(HIGH);checkLevel(HIGH);}
  editorFinalLevel=finalLevel;
  radio.tx.clear();
  Serial.rx={'A'};
  editorChecks=0;editorReads=0;
  serialAvailableHook=[] {
    if(!Serial.rx.empty())return;
    assert(!outputController.logicalSignal()&&!playbackEngine.enabled());
    assert(radio.tx.empty()&&EEPROM.updates.empty()&&delays.empty());
    if(editorChecks==0) editorReads=gpioReads.size();
    assert(gpioReads.size()==editorReads);
    pinInputs[C::PIN_BUTTON_]=editorChecks%2?LOW:HIGH;
    mockMillis+=5;
    if(++editorChecks==20) {
      pinInputs[C::PIN_BUTTON_]=editorFinalLevel;
      Serial.rx={'\n','\n'};
      serialAvailableHook=nullptr;
    }
  };
  application.service();
  assert(editorChecks==20&&!application.localKeyActive()&&Serial.rx.empty());
  assert(outputController.logicalSignal()&&playbackEngine.enabled()&&playbackEngine.state()==PlaybackEngine::State::MARK);
  assert(messageStore.messageLength()==1&&messageStore.message()[0]=='A');
  assert(radio.tx.size()==(role==Role::MASTER?3:0));
  if(role==Role::MASTER) assert(radio.tx==messagePackets("A"));
  assert(delays==(role==Role::MASTER?std::vector<uint32_t>{10,10}:std::vector<uint32_t>{}));
  mockMillis+=10;application.service();assert(!application.localKeyActive());
  delays.clear();radio.tx.clear();
  key(HIGH);assert(!application.localKeyActive());
  key(LOW);assert(application.localKeyActive());checkLevel(LOW);
  ++nCases;
}
static void keyTakeover() {
  fixture(Role::MASTER,true);
  application.service();
  assert(playbackEngine.state()==PlaybackEngine::State::MARK);
  key(LOW);
  // Local keying interrupts playback without waiting for the repetition pause.
  checkLevel(LOW);
  assert(application.localKeyActive()&&!playbackEngine.enabled());
  command("^0");
  assert(Serial.rx.empty()&&!outputController.logicalSignal()&&!playbackEngine.enabled());
  assert(!application.localKeyActive()&&delays.empty());
  mockMillis+=100;application.service();checkLevel(HIGH);
  assert(!application.localKeyActive());
  key(HIGH);assert(!application.localKeyActive());
  key(LOW);assert(application.localKeyActive());checkLevel(LOW);
  ++nCases;

  for(bool enabled:{false,true}) {
    fixture(Role::SLAVE,false);
    playbackEngine.setEnabled(enabled);
    if(enabled) messageStore.clearMessage();
    key(LOW);
    assert(application.localKeyActive());
    checkLevel(LOW);
    key(HIGH);checkLevel(HIGH);
    auto before=EEPROM.data;
    auto avail=radio.availabilityChecks,reads=radio.reads;
    for(Type token:{Type::BEGIN,Type::DATA,Type::END,Type::MANUAL_SET,
                  Type::MANUAL_REFRESH,Type::SPEED,Type::PAUSE,Type::FOLLOWER,static_cast<Type>(99)}) {
      radio.rx.push_back(radioControl(token,1));
    }
    Serial.rx={'^','0','\n'};
    mockMillis+=10000;application.service();checkLevel(HIGH);
    assert(application.localKeyActive()&&!playbackEngine.enabled());
    assert(radio.rx.size()==9&&radio.availabilityChecks==avail&&radio.reads==reads);
    assert(Serial.rx.size()==3&&radio.tx.empty()&&EEPROM.data==before);
    key(LOW);checkLevel(LOW);
    assert(radio.rx.size()==9&&Serial.rx.size()==3);
    ++nCases;
  }
}
static void receivePriority() {
  fixture(Role::SLAVE,true);
  auto frames=messagePackets("NEW");
  const auto old=EEPROM.data;
  radio.rx.push_back(frames[0]);application.service();
  radio.rx.push_back(frames[1]);application.service();
  assert(messageStore.stagedLength()==3&&!outputController.logicalSignal()&&!playbackEngine.enabled());
  // A held fragment must not delay local key takeover, even with END queued.
  pinInputs[C::PIN_BUTTON_]=LOW;application.service();mockMillis+=5;
  radio.rx.push_back(frames.back());auto reads=radio.reads;
  application.service();
  assert(application.localKeyActive()&&outputController.logicalSignal()&&radio.reads==reads);
  assert(messageStore.stagedLength()==0&&EEPROM.data==old&&EEPROM.updates.empty());
  assert(radio.rx.size()==1&&delays.empty());
  key(HIGH);mockMillis+=1000;application.service();
  assert(application.localKeyActive()&&!outputController.logicalSignal()&&radio.rx.size()==1);
  ++nCases;

  fixture(Role::SLAVE,false);
  radio.rx.push_back(frames[0]);application.service();
  radio.rx.push_back(frames[1]);application.service();
  for(auto p:{radioControl(Type::SPEED,150),radioControl(Type::PAUSE,2000),radioControl(Type::FOLLOWER,1),radioControl(Type::MANUAL_REFRESH,1)}) {
    radio.rx.push_back(p);application.service();
    assert(!playbackEngine.enabled()&&!outputController.logicalSignal()&&messageStore.stagedLength()==3);
  }
  assert(messageStore.dotDuration()==150&&messageStore.pauseDuration()==2000&&messageStore.followerEnabled());
  radio.rx.push_back(frames.back());application.service();
  assert(messageStore.messageLength()==3&&std::memcmp(messageStore.message(),"NEW",3)==0&&playbackEngine.enabled());
  assert(delays.empty()&&radio.tx.empty());++nCases;

  for(bool on:{false,true}) {
    fixture(Role::SLAVE,false);const auto prior=EEPROM.data;
    radio.rx.push_back(frames[0]);radio.rx.push_back(frames[1]);radio.rx.push_back(radioControl(Type::MANUAL_SET,on));radio.rx.push_back(frames.back());
    for(unsigned i=0;i<4;i++) application.service();
    assert(messageStore.stagedLength()==0&&EEPROM.data==prior&&EEPROM.updates.empty());
    assert(!playbackEngine.enabled()&&outputController.logicalSignal()==on&&delays.empty()&&radio.tx.empty());
    ++nCases;
  }
}
static void commandPriority(Role role) {
  for(std::string action:{"^","^0","^1","", "A\n"}) {
    fixture(role,true);
    command("^0");
    pinInputs[C::PIN_BUTTON_]=LOW;application.service();
    mockMillis+=5;radio.tx.clear();
    command(action);
    assert(!application.localKeyActive());
    mockMillis+=5;application.service();assert(!application.localKeyActive());
    if(action=="^"||action=="^0"||action=="") assert(!outputController.logicalSignal());
    if(action=="^1") assert(outputController.logicalSignal());
    if(action=="^") assert(playbackEngine.state()==PlaybackEngine::State::MESSAGE_PAUSE&&radio.tx.empty());
    else if(role==Role::MASTER) {
      if(action=="^0"||action=="^1") assert(radio.tx.size()==1&&packetType(radio.tx[0])==Type::MANUAL_SET);
      else assert(radio.tx==messagePackets(action.empty()?"":"A"));
    }
    key(HIGH);key(LOW);assert(application.localKeyActive()&&!playbackEngine.enabled());
    ++nCases;
  }
  // Explicit resume while a local key is held must not allow level-triggered re-entry.
  fixture(role,true);
  key(LOW);radio.tx.clear();
  command("^");
  assert(!application.localKeyActive()&&!outputController.logicalSignal());
  if(role==Role::MASTER) assert(radio.tx==std::vector<Packet>{radioControl(Type::MANUAL_SET,0)});
  else assert(radio.tx.empty());
  mockMillis+=10;application.service();
  assert(!application.localKeyActive()&&playbackEngine.state()==PlaybackEngine::State::MESSAGE_PAUSE);
  key(HIGH);key(LOW);key(HIGH);
  mockMillis+=messageStore.pauseDuration();application.service();
  assert(application.localKeyActive()&&!outputController.logicalSignal());
  if(role==Role::MASTER) {
    assert(radio.tx==std::vector<Packet>({radioControl(Type::MANUAL_SET,0),radioControl(Type::MANUAL_SET,1),
                                        radioControl(Type::MANUAL_SET,0),radioControl(Type::MANUAL_REFRESH,0)}));
  } else assert(radio.tx.empty());
  ++nCases;
  fixture(role,true,false);
  key(LOW);radio.tx.clear();
  command("^");
  assert(!application.localKeyActive()&&playbackEngine.state()==PlaybackEngine::State::IDLE);
  assert(delays==(role==Role::MASTER?std::vector<uint32_t>{10}:std::vector<uint32_t>{}));
  delays.clear();checkLevel(HIGH);
  if(role==Role::MASTER) {
    auto expected=messagePackets("");
    expected.insert(expected.begin(),radioControl(Type::MANUAL_SET,0));
    assert(radio.tx==expected);
  } else assert(radio.tx.empty());
  mockMillis+=10;application.service();assert(!application.localKeyActive());
  ++nCases;
  // An invalid command completed on the same iteration must not suppress the key.
  fixture(role,true,false);
  pinInputs[C::PIN_BUTTON_]=LOW;application.service();mockMillis+=5;
  command("^2");assert(application.localKeyActive());checkLevel(LOW);
  ++nCases;
}
static void settingsWhileKeying(Role role) {
  fixture(role,true);
  key(LOW);checkLevel(LOW);
  radio.tx.clear();
  Serial.rx={'^'};application.service();
  assert(application.localKeyActive());checkLevel(LOW);
  key(HIGH);checkLevel(HIGH);
  Serial.rx={'2','\n'};application.service();
  assert(application.localKeyActive());checkLevel(HIGH);
  key(LOW);checkLevel(LOW);
  for(std::string input:std::vector<std::string>{"*s0","*s999999999999","^2",">2","*"+std::string(70,'9')}) {
    auto before=EEPROM.data;
    auto sent=radio.tx.size();
    command(input);application.service();
    assert(application.localKeyActive()&&EEPROM.data==before&&radio.tx.size()==sent);
    checkLevel(LOW);
  }
  command("*s150");command("*p2000");command(">0");
  assert(application.localKeyActive()&&!playbackEngine.enabled());
  assert(messageStore.dotDuration()==150&&messageStore.pauseDuration()==2000&&!messageStore.followerEnabled());
  checkLevel(LOW);
  command(">1");checkLevel(LOW);
  assert(application.localKeyActive());
  key(HIGH);checkLevel(HIGH);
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
  pinInputs[C::PIN_BUTTON_]=LOW;manualControl.sampleKey();assert(!pressed());
  mockMillis+=5;manualControl.sampleKey();assert(pressed()&&manualControl.keyDepressed());
  pinInputs[C::PIN_BUTTON_]=HIGH;manualControl.sampleKey();assert(pressed());
  mockMillis+=5;manualControl.sampleKey();assert(!pressed()&&manualControl.keyReleased());
  // Exhaustive debounced key patterns, serviced one pass at a time.
  for(Role role:{Role::MASTER,Role::STANDALONE,Role::SLAVE})for(bool follower:{false,true}) {
    for(unsigned len=1;len<=6;len++) for(unsigned mask=0;mask<(1U<<len);mask++) {
      std::vector<int> seq;
      for(unsigned i=0;i<len;i++)seq.push_back((mask>>i)&1?LOW:HIGH);
      checkKeySequence(role,follower,seq);
    }
  }
  rejectBounce();checkCommands(Role::MASTER);checkCommands(Role::STANDALONE);remote();keyTakeover();receivePriority();
  for(Role role:{Role::MASTER,Role::STANDALONE}) {
    for(int initial:{LOW,HIGH}) for(int final:{LOW,HIGH}) editorWhileKeying(role,initial,final);
    commandPriority(role);settingsWhileKeying(role);
  }
  std::cout<<nCases<<" debounced key, serial and remote manual cases passed\n";
}
