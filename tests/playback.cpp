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
#include "playback_clock.h"
#include <cassert>
#include <iostream>
#include <vector>
#include <string>
#include <cstring>

SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs,pinWrites;
std::vector<uint32_t> delays;
using C=Configuration;
using Role=C::Role;
using Packet=RF24::Packet;
using State=PlaybackEngine::State;
static unsigned cases=0;
static void clearTrace() {
  delays.clear(); phases.clear(); gpioEvents.clear(); gpioReads.clear();
  Serial.output.clear(); Serial.rx.clear(); radio.tx.clear(); radio.rx.clear();
  EEPROM.clearLog(); serialAvailableHook=nullptr; radioWriteHook=nullptr;
  radioAvailableHook=nullptr; eepromUpdateHook=nullptr;
}
static void field(int offset,uint32_t value) {
  for(int i=0;i<4;i++) EEPROM.data[offset+i]=(value>>(8*i))&255;
}
static void fixture(Role role,std::string message,bool follower=false,uint32_t dot=100,uint32_t pause=3000) {
  playbackEngine.setEnabled(false);
  application=Application(); serialConsole=SerialConsole(); Serial.txSpace=64;
  pinInputs.fill(HIGH);selectConfiguration(role!=Role::STANDALONE,role!=Role::SLAVE);
  EEPROM.data.fill(0xA5);for(size_t i=0;i<message.size();i++) EEPROM.data[i]=message[i];
  if(message.size()<MessageStore::MESSAGE_SIZE) EEPROM.data[message.size()]=0;
  field(240,dot);field(244,pause);field(248,follower);
  bool initialized;assert(messageStore.begin(initialized)==nullptr&&!initialized);
  outputController.setErrorIndicator(false);outputController.setFollower(follower);outputController.setOutput(false);
  playbackEngine.setEnabled(true);mockMillis=0;clearTrace();
}
static void queue(std::string text) {
  for(unsigned char c:text)Serial.rx.push_back(c);
}
static void command(std::string text) {
  queue(text);
  for(unsigned i=0;!Serial.rx.empty()&&i<100;i++)application.service();
  assert(Serial.rx.empty());
}
static void quiet() {
  assert(delays.empty()&&phases.empty()&&gpioEvents.empty()&&gpioReads.empty()&&Serial.output.empty());
  assert(EEPROM.updates.empty()&&radio.tx.empty());
}
static void inactive(Role role,bool follower) {
  for(std::string message:{"","E","$0"})for(bool state:{false,true}) {
    fixture(role,message,follower);
    playbackEngine.setEnabled(false);outputController.setOutput(state);clearTrace();
    const auto avail=radio.availabilityChecks;Serial.rx.push_back('x');radio.rx.push_back(Packet{});
    playbackEngine.service();quiet();assert(outputController.logicalSignal()==state&&!playbackEngine.enabled());
    assert(radio.availabilityChecks==avail&&radio.rx.size()==1&&Serial.rx.size()==1);
    if(message.empty()) {
      playbackEngine.setEnabled(true);playbackEngine.service();quiet();
      assert(outputController.logicalSignal()==state&&playbackEngine.enabled());
    }
    ++cases;
  }
}
static void repeat(Role role,bool follower) {
  fixture(role,"E$5_ E",follower);
  auto before=EEPROM.data;
  collectPlaybackCycle();assert(!outputController.logicalSignal());
  const auto p=phases;
  assert(Serial.output=="E$5_ E\n"&&delays.empty()&&EEPROM.data==before);
  clearTrace();collectPlaybackCycle();
  assert(phases==p&&delays.empty()&&Serial.output=="E$5_ E\n");
  assert(radio.tx.empty()&&EEPROM.updates.empty()&&EEPROM.data==before);
  fixture(role,"E$",follower);collectPlaybackCycle();clearTrace();collectPlaybackCycle();
  assert((phases==std::vector<std::tuple<bool,bool,uint32_t>>{{true,false,100},{false,false,300},{false,false,3000}}));
  assert(Serial.output=="E$\n");
  ++cases;
}
static void enterPhase(State target) {
  for(unsigned i=0;i<100;i++) {
    application.service();
    if(playbackEngine.state()==target)return;
    advancePlaybackInterval();
  }
  assert(false);
}
static void cancellation(Role role) {
  for(State target:{State::PREPARE,State::MARK,State::SPACE,State::MESSAGE_PAUSE}) {
    for(bool value:{false,true}) {
      fixture(role,"_TE",true);
      enterPhase(target);
      const uint32_t interval=playbackEngine.intervalDuration();
      if(interval)mockMillis+=interval/2;
      if(role==Role::SLAVE) {
        radio.rx.push_back(radioControl(Type::MANUAL_SET,value));
        application.service();
      } else command(value?"^1\n":"^0\n");
      assert(!playbackEngine.enabled()&&outputController.logicalSignal()==value);
      assert(playbackEngine.state()==State::IDLE&&playbackEngine.intervalDuration()==0);
      assert(delays.empty()&&EEPROM.updates.empty());
      clearTrace();mockMillis+=1000000;application.service();
      if(role==Role::SLAVE&&value) {
        assert(!outputController.logicalSignal()&&!playbackEngine.enabled());
        assert(Serial.output=="Remote manual-control timeout\n"&&pinWrites[C::PIN_RED]==HIGH);
      } else {
        assert(outputController.logicalSignal()==value&&gpioEvents.empty()&&Serial.output.empty());
      }
      if(role==Role::MASTER) assert(radio.tx==std::vector<Packet>{radioControl(Type::MANUAL_REFRESH,value)});
      else assert(radio.tx.empty());
      ++cases;
    }
  }
}
static void followerDuringPlayback(Role role) {
  const unsigned commandCount=role==Role::SLAVE?2:4;
  for(bool initial:{false,true})for(unsigned cmd=0;cmd<commandCount;cmd++) {
    for(State target:{State::MARK,State::SPACE,State::MESSAGE_PAUSE}) {
      fixture(role,"T$5_ E",initial);
      enterPhase(target);
      const auto interval=playbackEngine.intervalDuration();
      const auto before=EEPROM.data;
      const auto display=Serial.output;
      const bool logical=outputController.logicalSignal();
      mockMillis+=interval/2;
      if(role==Role::SLAVE) {
        radio.rx.push_back(radioControl(Type::FOLLOWER,cmd?2:!initial));
        application.service();
      } else {
        std::string input=initial?">0\r":">1\r";
        if(cmd==1)input=">2\r";
        if(cmd==2)input=">"+std::string(63,'X')+"\r";
        if(cmd==3)input=std::string(">1\0\r",4);
        command(input);
      }
      assert(playbackEngine.state()==target&&playbackEngine.intervalDuration()==interval);
      assert(outputController.logicalSignal()==logical);
      assert(messageStore.followerEnabled()==(cmd?initial:!initial));
      for(size_t i=0;i<before.size();i++)if(i!=248)assert(EEPROM.data[i]==before[i]);
      assert(EEPROM.updates.size()==(cmd?0:4));
      assert(radio.tx.size()==(role==Role::MASTER&&!cmd?1:0));
      if(!radio.tx.empty())assert(packetType(radio.tx[0])==Type::FOLLOWER&&controlValue(radio.tx[0])==!initial);
      mockMillis+=interval-interval/2-1;application.service();
      assert(playbackEngine.state()==target&&outputController.logicalSignal()==logical);
      mockMillis++;application.service();assert(playbackEngine.state()!=target);
      assert(Serial.output.compare(0,display.size(),display)==0&&delays.empty());
      ++cases;
    }
  }
}
static void followerDiagnostics() {
  for (bool initial : {false, true}) {
    for (bool follow : {false, true}) {
      for (int txSpace : {0, 47, 48, 64}) {
        fixture(Role::SLAVE, "TE", initial);
        enterPhase(State::MARK);
        const auto interval = playbackEngine.intervalDuration();
        const auto before = EEPROM.data;
        const auto display = Serial.output;
        mockMillis += interval / 2;
        Serial.txSpace = txSpace;
        radio.rx.push_back(radioControl(Type::FOLLOWER, follow));
        application.service();
        const std::string diagnostic = follow ? "\n-- Enabling secondary output\n" : "\n-- Disabling secondary output\n";
        assert(Serial.output == display + (txSpace >= 48 ? diagnostic : ""));
        assert(playbackEngine.state() == State::MARK && playbackEngine.intervalDuration() == interval);
        assert(outputController.logicalSignal() && messageStore.followerEnabled() == follow);
        assert(pinWrites[C::PIN_OUT2] == follow && pinWrites[C::PIN_RED] == LOW);
        assert(EEPROM.data[248] == follow);
        for (size_t i = 0; i < before.size(); i++) {
          if (i != 248) assert(EEPROM.data[i] == before[i]);
        }
        assert(radio.tx.empty() && radio.rx.empty() && delays.empty());
        mockMillis += interval - interval / 2 - 1;
        application.service();
        assert(playbackEngine.state() == State::MARK && outputController.logicalSignal());
        mockMillis++;
        application.service();
        assert(!outputController.logicalSignal() && playbackEngine.state() == State::SPACE);
        ++cases;
      }
    }
  }
}
static void followerEveryInterval(Role role) {
  const std::string message="E$5_ E%a";
  const unsigned commands=role==Role::SLAVE?2:4;
  auto normalize=[] {
    std::vector<std::pair<bool,uint64_t>> result;
    for(auto phase:phases) {
      const bool on=std::get<0>(phase);
      const auto ms=std::get<2>(phase);
      if(!result.empty()&&result.back().first==on)result.back().second+=ms;
      else result.emplace_back(on,ms);
    }
    return result;
  };
  fixture(role,message);collectPlaybackCycle();
  const auto nominal=normalize();
  const unsigned intervals=phases.size();
  for(bool initial:{false,true})for(unsigned cmd=0;cmd<commands;cmd++) {
    for(unsigned at=0;at<intervals;at++) {
      fixture(role,message,initial);
      unsigned position=0;
      bool paused=false,finished=false;
      for(unsigned i=0;i<1000;i++) {
        application.service();
        if(paused&&playbackEngine.state()==State::PREPARE) {
          finished=true;
          break;
        }
        if(playbackEngine.state()==State::MESSAGE_PAUSE)paused=true;
        const auto interval=playbackEngine.intervalDuration();
        if(!interval)continue;
        if(position++==at) {
          const auto state=playbackEngine.state();
          const auto logical=outputController.logicalSignal();
          advancePlaybackClock(interval/2);
          if(role==Role::SLAVE) {
            radio.rx.push_back(radioControl(Type::FOLLOWER,cmd?2:!initial));
            application.service();
          } else {
            std::string input=initial?">0\r":">1\r";
            if(cmd==1)input=">2\r";
            if(cmd==2)input=">"+std::string(63,'X')+"\r";
            if(cmd==3)input=std::string(">1\0\r",4);
            command(input);
          }
          assert(playbackEngine.state()==state&&outputController.logicalSignal()==logical);
          advancePlaybackClock(interval-interval/2);
        } else advancePlaybackClock(interval);
      }
      assert(finished&&position==intervals&&normalize()==nominal&&delays.empty());
      assert(messageStore.followerEnabled()==(cmd?initial:!initial));
      assert(EEPROM.updates.size()==(cmd?0:4));
      assert(radio.tx.size()==(role==Role::MASTER&&!cmd?1:0));
      ++cases;
    }
  }
}
static void partialCommands(Role role) {
  for(std::string prefix:{"^","*",">"}) {
    fixture(role,"TE");enterPhase(State::MARK);
    queue(prefix);application.service();
    assert(outputController.logicalSignal());
    mockMillis+=299;application.service();assert(outputController.logicalSignal());
    ++mockMillis;application.service();assert(!outputController.logicalSignal()&&playbackEngine.state()==State::SPACE);
    queue("X\n");application.service();
    assert(playbackEngine.enabled()&&playbackEngine.state()==State::SPACE);
    assert(EEPROM.updates.empty()&&delays.empty()&&radio.tx.empty());
    ++cases;
  }
  fixture(role,"TE");enterPhase(State::MARK);
  queue("^");application.service();mockMillis+=150;command("0\n");
  assert(!outputController.logicalSignal()&&!playbackEngine.enabled()&&delays.empty());
  ++cases;
}
static unsigned editChecks;
static void editorWhilePlaying(Role role) {
  fixture(role,"TE");enterPhase(State::MARK);editChecks=0;
  queue("A");
  serialAvailableHook=[] {
    if(!Serial.rx.empty())return;
    assert(!outputController.logicalSignal()&&!playbackEngine.enabled());
    assert(EEPROM.updates.empty()&&radio.tx.empty()&&delays.empty());
    if(++editChecks==20) {
      queue("\n\n");serialAvailableHook=nullptr;
    }
  };
  application.service();
  assert(editChecks==20&&outputController.logicalSignal()&&playbackEngine.enabled());
  assert(messageStore.messageLength()==1&&messageStore.message()[0]=='A');
  assert(radio.tx.size()==(role==Role::MASTER?3:0));
  if(role==Role::MASTER)assert(radio.tx==messagePackets("A"));
  assert(playbackEngine.state()==State::MARK&&playbackEngine.intervalDuration()==100);
  ++cases;
}
static void idleWithCommands(Role role) {
  for (std::string input : {">0\n", ">1\n", "^2\n", ">2\n", "*s0\n"}) {
    for (bool edited : {false, true}) {
      fixture(role, edited ? "OLD" : "E");
      if (edited) {
        radioWriteHook = [] { assert(!outputController.logicalSignal()); };
        command("E\n\n");
        radioWriteHook = nullptr;
        assert(playbackEngine.state() == State::MARK && outputController.logicalSignal());
        assert(messageStore.messageLength() == 1 && messageStore.message()[0] == 'E');
        assert(radio.tx.size() == (role == Role::MASTER ? 3 : 0));
        clearTrace();
      }
      const uint32_t start = mockMillis;
      for (unsigned i = 0; i <= 350; ++i) {
        mockMillis = start + i * 10;
        command(input);
        assert(playbackEngine.enabled());
        if (i < 10 || i >= 341) {
          assert(playbackEngine.state() == State::MARK && outputController.logicalSignal());
          assert(playbackEngine.intervalDuration() == 100);
        } else if (i < 40) {
          assert(playbackEngine.state() == State::SPACE && !outputController.logicalSignal());
          assert(playbackEngine.intervalDuration() == 300);
        } else if (i < 340) {
          assert(playbackEngine.state() == State::MESSAGE_PAUSE && !outputController.logicalSignal());
        } else {
          assert(playbackEngine.state() == State::PREPARE && !outputController.logicalSignal());
        }
      }
      assert(messageStore.messageLength() == 1 && messageStore.message()[0] == 'E');
      assert(delays.empty());
      ++cases;
    }
  }
}
static void radioDuringMark() {
  for(bool valid:{false,true}) {
    fixture(Role::SLAVE,"TE");enterPhase(State::MARK);
    const auto before=EEPROM.data;
    auto packets=messagePackets("E");
    radio.rx.push_back(packets[0]);radio.rx.push_back(packets[1]);
    if(valid) radio.rx.push_back(packets[2]);
    eepromUpdateHook=[] {assert(!outputController.logicalSignal());};
    application.service();
    assert(!playbackEngine.enabled()&&!outputController.logicalSignal()&&EEPROM.data==before&&EEPROM.updates.empty());
    assert(radio.rx.size()==(valid?2:1));
    application.service();
    assert(EEPROM.data==before&&EEPROM.updates.empty());
    if(valid) application.service();
    else {mockMillis+=1000;application.service();}
    eepromUpdateHook=nullptr;
    if(valid) {
      assert(messageStore.messageLength()==1&&messageStore.message()[0]=='E');
      assert(playbackEngine.enabled()&&outputController.logicalSignal()&&playbackEngine.intervalDuration()==100);
    } else {
      assert(EEPROM.data==before&&EEPROM.updates.empty()&&!playbackEngine.enabled()&&!outputController.logicalSignal());
      assert(std::memcmp(messageStore.message(),"TE",2)==0);
      assert(delays.empty()); // cooperative receive timeout
      application.service();assert(!outputController.logicalSignal());
    }
    assert(radio.rx.empty()&&radio.tx.empty());
    ++cases;
  }
}
static void timingChange(Role role) {
  fixture(role,"TE");enterPhase(State::MARK);
  auto input=[&](bool speed,uint32_t value) {
    if(role==Role::SLAVE) {
      radio.rx.push_back(radioControl(speed?Type::SPEED:Type::PAUSE,value));
      application.service();
    } else command(std::string(speed?"*s":"*p")+std::to_string(value)+"\n");
  };
  mockMillis+=50;input(true,UINT32_MAX/12+1);
  assert(outputController.logicalSignal()&&playbackEngine.state()==State::MARK&&EEPROM.updates.empty());
  eepromUpdateHook=[] {assert(!outputController.logicalSignal());};
  input(true,200);assert(!outputController.logicalSignal()&&playbackEngine.state()==State::MESSAGE_PAUSE);
  assert(playbackEngine.intervalDuration()==3000&&messageStore.dotDuration()==200);
  mockMillis+=1500;input(false,1000);
  assert(playbackEngine.state()==State::MESSAGE_PAUSE&&playbackEngine.intervalDuration()==1000);
  mockMillis+=999;application.service();assert(playbackEngine.state()==State::MESSAGE_PAUSE);
  ++mockMillis;application.service();assert(playbackEngine.state()==State::PREPARE&&!outputController.logicalSignal());
  application.service();assert(outputController.logicalSignal()&&playbackEngine.intervalDuration()==600);
  eepromUpdateHook=nullptr;
  assert(delays.empty());
  ++cases;
}
static void timingDiagnostics() {
  for (bool speed : {false, true}) {
    for (bool manual : {false, true}) {
      for (uint32_t value : {speed ? 300U : 6000U, speed ? UINT32_MAX / 12 : UINT32_MAX}) {
        for (int txSpace : {0, 47, 48, 64}) {
          fixture(Role::SLAVE, "TE", true);
          enterPhase(State::MARK);
          if (manual) {
            radio.rx.push_back(radioControl(Type::MANUAL_SET, 1));
            application.service();
          }
          const auto before = EEPROM.data;
          const auto display = Serial.output;
          Serial.txSpace = txSpace;
          radio.rx.push_back(radioControl(speed ? Type::SPEED : Type::PAUSE, value));
          application.service();
          const std::string diagnostic = std::string(speed ? "\n-- speed set to " : "\n-- pause set to ") + std::to_string(value) + "\n";
          // Cancellation of a partially logged message may print a newline first.
          const std::string cancellation = !manual && txSpace >= 2 ? "\n" : "";
          assert(Serial.output == display + cancellation + (txSpace >= 48 ? diagnostic : ""));
          assert(messageStore.dotDuration() == (speed ? value : 100));
          assert(messageStore.pauseDuration() == (speed ? 3000 : value));
          const size_t offset = speed ? MessageStore::OFFSET_ADDR_SPEED : MessageStore::OFFSET_ADDR_PAUSE;
          for (size_t i = 0; i < before.size(); i++) {
            if (i >= offset && i < offset + 4) {
              assert(EEPROM.data[i] == ((value >> (8 * (i - offset))) & 255));
            } else {
              assert(EEPROM.data[i] == before[i]);
            }
          }
          if (manual) {
            assert(!playbackEngine.enabled() && outputController.logicalSignal());
          } else {
            assert(playbackEngine.enabled() && !outputController.logicalSignal());
            assert(playbackEngine.state() == State::MESSAGE_PAUSE);
            const uint32_t pause = messageStore.pauseDuration();
            assert(playbackEngine.intervalDuration() == (pause > UINT32_MAX / 2 ? UINT32_MAX / 2 : pause));
          }
          assert(pinWrites[C::PIN_OUT2] == manual && pinWrites[C::PIN_RED] == LOW);
          assert(radio.tx.empty() && radio.rx.empty() && delays.empty());
          ++cases;
        }
      }
    }
  }
}
static void resumeCommand(Role role) {
  for(bool empty:{false,true})for(bool previousOn:{false,true}) {
    fixture(role,empty?"":"E",true);
    playbackEngine.setEnabled(false);outputController.setOutput(previousOn);
    command("^\n");
    assert(playbackEngine.enabled()&&!outputController.logicalSignal()&&EEPROM.updates.empty());
    if(!empty) {
      assert(radio.tx.empty()&&playbackEngine.state()==State::MESSAGE_PAUSE);
      mockMillis+=2999;application.service();assert(radio.tx.empty()&&!outputController.logicalSignal());
      ++mockMillis;application.service();assert(!outputController.logicalSignal());
      assert(radio.tx.size()==(role==Role::MASTER?3:0));
      application.service();assert(outputController.logicalSignal());
    } else {
      assert(radio.tx.size()==(role==Role::MASTER?2:0));
      application.service();assert(!outputController.logicalSignal());
    }
    if(role==Role::MASTER) assert(radio.tx==messagePackets(empty?"":"E"));
    ++cases;
  }
  fixture(role,"E");command("^\n");mockMillis+=100;command("^0\n");
  mockMillis+=10000;application.service();
  assert(!playbackEngine.enabled()&&!outputController.logicalSignal());
  if(role==Role::MASTER) {
    assert(radio.tx==std::vector<Packet>({radioControl(Type::MANUAL_SET,0),radioControl(Type::MANUAL_REFRESH,0)}));
  } else assert(radio.tx.empty());
  ++cases;
}
static void rolloverAndLateService() {
  fixture(Role::STANDALONE,"TE");
  mockMillis=UINT32_MAX-150;application.service();
  mockMillis+=299;application.service();assert(outputController.logicalSignal());
  mockMillis+=51;application.service();assert(!outputController.logicalSignal()&&playbackEngine.intervalDuration()==300);
  mockMillis+=299;application.service();assert(!outputController.logicalSignal());
  ++mockMillis;application.service();assert(outputController.logicalSignal()&&playbackEngine.intervalDuration()==100);
  assert(delays.empty());++cases;
  fixture(Role::STANDALONE,"% ",false,UINT32_MAX/12,UINT32_MAX);
  mockMillis=UINT32_MAX-5;
  collectPlaybackCycle();
  uint64_t total=0;
  for(auto p:phases) {assert(!std::get<0>(p));total+=std::get<2>(p);}
  assert(total==uint64_t(12)*(UINT32_MAX/12)+UINT32_MAX&&delays.empty());
  ++cases;
}
static void statusAndBackpressure() {
  fixture(Role::STANDALONE,"*E");
  Serial.txSpace=0;application.service();
  assert(!outputController.logicalSignal()&&pinWrites[C::PIN_RED]==HIGH);
  mockMillis+=99;application.service();assert(pinWrites[C::PIN_RED]==HIGH);
  outputController.setErrorIndicator(true);++mockMillis;application.service();
  assert(pinWrites[C::PIN_RED]==HIGH&&pinWrites[C::PIN_OUT2]==HIGH);
  outputController.setErrorIndicator(false);assert(pinWrites[C::PIN_RED]==LOW);
  mockMillis+=400;application.service();assert(outputController.logicalSignal());
  assert(Serial.output.empty()&&delays.empty());++cases;
  fixture(Role::STANDALONE,std::string(240,'_'));
  for(unsigned i=0;i<240;i++) {
    playbackEngine.service();
    assert(Serial.output.size()==i+1&&playbackEngine.state()==State::PREPARE&&!outputController.logicalSignal());
  }
  playbackEngine.service();assert(playbackEngine.state()==State::MESSAGE_PAUSE);
  assert(delays.empty());++cases;
}
int main() {
  assert(playbackEngine.enabled());
  pinInputs.fill(HIGH);pinWrites.fill(LOW);adcRaw=1023;
  outputController.begin();manualControl.begin();
#ifdef _MORSER24_USE_PWM
  outputController.initPWM();
#endif
  for(Role role:{Role::MASTER,Role::STANDALONE,Role::SLAVE}) {
    for(bool follower:{false,true}) {inactive(role,follower);repeat(role,follower);}
    cancellation(role);followerDuringPlayback(role);followerEveryInterval(role);timingChange(role);
    if(role!=Role::SLAVE) {partialCommands(role);editorWhilePlaying(role);idleWithCommands(role);resumeCommand(role);}
  }
  followerDiagnostics();
  timingDiagnostics();
  radioDuringMark();rolloverAndLateService();statusAndBackpressure();
  std::cout<<cases<<" cooperative playback, cancellation, input, radio, timing and diagnostics cases passed\n";
}
