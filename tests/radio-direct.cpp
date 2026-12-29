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
static Packet control(int token,uint32_t value) {
  Packet p{};p[0]=token;
  for(int i=1;i<=4;i++) p[i]=(value>>(8*(4-i)))&255;
  return p;
}
static Packet text(std::string s) {
  Packet p{};p[0]=RT::TOKEN_MESSAGE;
  for(size_t i=0;i<s.size();i++)p[i+1]=s[i];return p;
}
int main() {
  pinInputs.fill(HIGH);pinWrites.fill(LOW);
  selectConfiguration(true,false);
  EEPROM.data.fill(0xA5);EEPROM.data[0]='O';EEPROM.data[1]=0;field(240,100);field(244,3000);field(248,0);
  bool initialized;assert(messageStore.begin(initialized)==nullptr&&!initialized);
  // A slave cannot transmit even if its transport API is called directly.
  for(bool enabled:{false,true}) {
    playbackEngine.setEnabled(enabled);radioTransport.transmitMessage();radioTransport.transmitInteger(RT::TOKEN_MANUAL,1);
    assert(radio.tx.empty()&&playbackEngine.enabled()==enabled);
  }
  unsigned cases=0;
  for(int token:{0,1,2,3,5,255}) for(uint32_t value:{0U,1U,0x01020304U,0x80000000U,0xFFFFFFFFU}) {
    radio.rx.push_back(control(token,value));auto reads=radio.reads;
    assert(radioTransport.available()&&radioTransport.peekPacketType()==token);
    assert(radioTransport.available()&&radioTransport.peekPacketType()==token&&radio.reads==reads+1);
    assert(radioTransport.takePacket()==token&&radioTransport.decodeInteger()==value&&radio.reads==reads+1);
    assert(!radioTransport.available());++cases;
  }
  // All legal committed lengths, using the legacy zero termination and 31-byte blocks.
  for(size_t n=0;n<=240;n++) {
    std::string expected(n,'A');
    for(size_t i=0;i<n;i+=31) radio.rx.push_back(text(expected.substr(i,31)));
    radio.rx.push_back(text(""));
    assert(radioTransport.available()&&radioTransport.takePacket()==RT::TOKEN_MESSAGE);
    playbackEngine.setEnabled(false);outputController.setOutput(true);gpioEvents.clear();
    assert(radioTransport.receiveMessage());
    assert(!playbackEngine.enabled()&&outputController.logicalSignal()&&gpioEvents.empty());
    assert(messageStore.messageLength()==n&&std::string(reinterpret_cast<const char*>(messageStore.message()),n)==expected);
    assert(radio.rx.empty()&&!radioTransport.available()&&radio.tx.empty());++cases;
  }
  // Receive failure neither drives outputs nor commits a staged replacement.
  auto prior=EEPROM.data;EEPROM.clearLog();delays.clear();
  radio.rx.push_back(text("PARTIAL"));
  assert(radioTransport.available()&&radioTransport.takePacket()==RT::TOKEN_MESSAGE);
  assert(!radioTransport.receiveMessage()&&delays==std::vector<uint32_t>(100,10));
  assert(EEPROM.data==prior&&EEPROM.updates.empty()&&messageStore.stagedLength()==0);
  assert(!playbackEngine.enabled()&&outputController.logicalSignal()&&gpioEvents.empty());++cases;
  selectConfiguration(false,true);auto reads=radio.reads,checks=radio.availabilityChecks,starts=radio.starts;
  assert(radioTransport.begin()==nullptr&&!radioTransport.available());
  radioTransport.transmitMessage();radioTransport.transmitInteger(RT::TOKEN_MANUAL,1);
  assert(radio.reads==reads&&radio.availabilityChecks==checks&&radio.starts==starts&&radio.tx.empty());++cases;
  std::cout<<cases<<" direct transport cases passed (cached packets, endian decoding, all message lengths, rollback, role guards and independent playback/output)\n";
}
