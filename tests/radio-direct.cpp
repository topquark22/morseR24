#include "Application.h"
#include "Configuration.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "ManualControl.h"
#include "PlaybackEngine.h"
#include "SerialConsole.h"
#include "RadioTransport.h"
#include "EEPROM.h"
#include "test_helpers.h"
#include <cassert>
#include <iostream>
#include <string>
#include <vector>
#define radio (*mockRadio)
SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs,pinWrites;
std::vector<uint32_t> delays;
using Packet=RF24::Packet;
using RT=RadioTransport;
static void field(int offset,uint32_t v) {
  for(int i=0;i<4;i++) EEPROM.data[offset+i]=(v>>(8*i))&255;
}
using Result=RT::ReceiveResult;
static RT::ReceiveEvent deliver(Packet packet) {
  radio.rx.push_back(packet);
  auto reads=radio.reads;
  auto event=radioTransport.serviceReceive();
  assert(radio.reads==reads+1);
  return event;
}
int main() {
  pinInputs.fill(HIGH);pinWrites.fill(LOW);
  selectConfiguration(true,false);
  EEPROM.data.fill(0xA5);EEPROM.data[0]='O';EEPROM.data[1]=0;field(240,100);field(244,3000);field(248,0);
  bool initialized;assert(messageStore.begin(initialized)==nullptr&&!initialized);
  // A slave cannot transmit even if its transport API is called directly.
  for(bool enabled:{false,true}) {
    playbackEngine.setEnabled(enabled);radioTransport.transmitMessage();radioTransport.transmitControl(Type::MANUAL_SET,1);
    assert(radio.tx.empty()&&playbackEngine.enabled()==enabled);
  }
  unsigned cases=0;
  for(Type type:{Type::MANUAL_SET,Type::MANUAL_REFRESH,Type::SPEED,Type::PAUSE,Type::FOLLOWER,static_cast<Type>(255)}) {
    for(uint32_t value:{0U,1U,0x01020304U,0x80000000U,0xFFFFFFFFU}) {
      auto event=deliver(radioControl(type,value));
      bool valid=type==Type::SPEED||type==Type::PAUSE||(type!=static_cast<Type>(255)&&value<=1);
      assert(event.result==(valid?Result::CONTROL:Result::INVALID_PACKET));
      if(valid) assert(event.type==type&&event.value==value);
      assert(radioTransport.serviceReceive().result==Result::NONE);++cases;
    }
  }
  playbackEngine.setEnabled(false);outputController.setOutput(true);gpioEvents.clear();
  // All legal committed lengths, with exactly one read per service call.
  for(size_t n=0;n<=240;n++) {
    std::string expected(n,'A');
    auto packets=messagePackets(expected);
    auto prior=EEPROM.data;EEPROM.clearLog();
    radio.rx.assign(packets.begin(),packets.end());
    for(size_t i=0;i<packets.size();i++) {
      auto reads=radio.reads;
      auto event=radioTransport.serviceReceive();
      assert(radio.reads==reads+1&&radio.rx.size()==packets.size()-i-1);
      assert(event.result==(i==0?Result::MESSAGE_STARTED:i+1==packets.size()?Result::MESSAGE_COMMITTED:Result::NONE));
      if(i+1<packets.size()) assert(EEPROM.data==prior&&EEPROM.updates.empty());
    }
    assert(!playbackEngine.enabled()&&outputController.logicalSignal()&&gpioEvents.empty());
    assert(messageStore.messageLength()==n&&std::string(reinterpret_cast<const char*>(messageStore.message()),n)==expected);
    assert(radio.rx.empty()&&radioTransport.serviceReceive().result==Result::NONE&&radio.tx.empty());++cases;
  }
  auto prior=EEPROM.data;EEPROM.clearLog();delays.clear();
  auto unchanged=[&] {
    assert(EEPROM.data==prior&&EEPROM.updates.empty()&&messageStore.stagedLength()==0);
    assert(!playbackEngine.enabled()&&outputController.logicalSignal()&&gpioEvents.empty()&&delays.empty());
    ++cases;
  };
  auto frames=messagePackets(std::string(30,'B'));
  auto start=[&] {assert(deliver(frames[0]).result==Result::MESSAGE_STARTED);};
  auto accept=[&] {assert(deliver(frames[1]).result==Result::NONE);};
  // Out-of-order DATA; missing DATA at END; conflicting duplicate.
  start();assert(deliver(frames[2]).result==Result::MESSAGE_FAILED);unchanged();
  start();accept();assert(deliver(frames.back()).result==Result::MESSAGE_FAILED);unchanged();
  start();accept();auto bad=frames[1];bad[3]='C';
  assert(deliver(bad).result==Result::MESSAGE_FAILED);unchanged();
  // Invalid padding, NUL, first-byte EEPROM sentinel, and CRC mismatch.
  start();accept();bad=frames[2];bad[4]=1;
  assert(deliver(bad).result==Result::MESSAGE_FAILED);unchanged();
  start();bad=frames[1];bad[3]=0;
  assert(deliver(bad).result==Result::MESSAGE_FAILED);unchanged();
  start();bad=frames[1];bad[3]=255;
  assert(deliver(bad).result==Result::MESSAGE_FAILED);unchanged();
  start();bad=frames[1];bad[3]='C';
  assert(deliver(bad).result==Result::NONE);
  assert(deliver(frames[2]).result==Result::NONE);
  assert(deliver(frames.back()).result==Result::MESSAGE_FAILED);unchanged();
  start();accept();assert(deliver(frames[2]).result==Result::NONE);
  bad=frames.back();bad[3]^=1;
  assert(deliver(bad).result==Result::MESSAGE_FAILED);unchanged();
  // Duplicates, malformed BEGIN, and independent controls cannot move the deadline.
  mockMillis=UINT32_MAX-500;start();mockMillis+=100;accept();
  mockMillis+=999;
  assert(deliver(frames[1]).result==Result::NONE);
  bad=frames[0];bad[2]=241;
  assert(deliver(bad).result==Result::INVALID_PACKET);
  assert(deliver(radioControl(Type::FOLLOWER,1)).result==Result::CONTROL);
  ++mockMillis;
  radio.rx.push_back(frames.back());
  auto reads=radio.reads;
  assert(radioTransport.serviceReceive().result==Result::MESSAGE_TIMEOUT&&radio.reads==reads);
  assert(radioTransport.serviceReceive().result==Result::NONE&&radio.rx.empty());unchanged();
  // The RF24 availability/read sequence can cross the inactivity deadline.
  for(uint32_t startMs:{100U,UINT32_MAX-500}) {
    for(uint32_t elapsed:{998U,999U}) {
      mockMillis=startMs;start();mockMillis+=elapsed;
      radioAvailableHook=[] {++mockMillis;radioAvailableHook=nullptr;};
      const auto event=deliver(frames[1]);
      if(elapsed==999) {
        assert(event.result==Result::MESSAGE_TIMEOUT);
        assert(deliver(frames[2]).result==Result::NONE);
        assert(deliver(frames.back()).result==Result::NONE);
      } else {
        assert(event.result==Result::NONE&&messageStore.stagedLength()==29);
        ++mockMillis;
        assert(deliver(frames[2]).result==Result::NONE);
        radioTransport.cancelReceive();
      }
      unchanged();
    }
  }
  // Cancellation and a later orphaned fragment must not commit.
  start();accept();radioTransport.cancelReceive();
  assert(deliver(frames[2]).result==Result::NONE);
  assert(deliver(frames.back()).result==Result::NONE);unchanged();
  // A new BEGIN supersedes a partial message; identical duplicate DATA is harmless.
  start();accept();
  auto replacement=messagePackets("NEW");
  assert(deliver(replacement[0]).result==Result::MESSAGE_STARTED);
  assert(deliver(replacement[1]).result==Result::NONE);
  assert(deliver(replacement[1]).result==Result::NONE);
  assert(EEPROM.data==prior&&EEPROM.updates.empty());
  assert(deliver(replacement[2]).result==Result::MESSAGE_COMMITTED);
  assert(messageStore.messageLength()==3&&std::memcmp(messageStore.message(),"NEW",3)==0);++cases;
  selectConfiguration(false,true);reads=radio.reads;auto checks=radio.availabilityChecks,starts=radio.starts;
  assert(radioTransport.begin()==nullptr&&radioTransport.serviceReceive().result==Result::NONE);
  radioTransport.transmitMessage();radioTransport.transmitControl(Type::MANUAL_SET,1);
  assert(radio.reads==reads&&radio.availabilityChecks==checks&&radio.starts==starts&&radio.tx.empty());++cases;
  std::cout<<cases<<" direct transport cases passed (controls, all lengths, atomic commit, malformed fragments, rollover, cancellation, role guards and independent output)\n";
}
