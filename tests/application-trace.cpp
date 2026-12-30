#include "Application.h"
#include "Configuration.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "ManualControl.h"
#include "PlaybackEngine.h"
#include "SerialConsole.h"
#include "RadioTransport.h"
#include "test_helpers.h"
#include "EEPROM.h"
#include "playback_clock.h"
#include <cassert>
#include <iostream>
#include <iomanip>
#include <string>
#include <vector>
#include <cstring>
#define radio (*mockRadio)
SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs,pinWrites;
std::vector<uint32_t> delays;
void setup();
void loop();
using RT=RadioTransport;
using Packet=RF24::Packet;

static void hexText(const std::string& text) {
  for(unsigned char c:text) std::cout<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(c);
  std::cout<<std::dec<<'|';
}
static void field(int offset,uint32_t v) {
  for(int i=0;i<4;i++) EEPROM.data[offset+i]=(v>>(8*i))&255;
}
static void record(const char* label) {
  std::cout<<label<<'|';hexText(Serial.output);
  for(auto p:radio.tx) hexText(std::string(reinterpret_cast<char*>(p.data()),p.size()));
  std::cout<<'|';
  for(auto p:radio.rx) hexText(std::string(reinterpret_cast<char*>(p.data()),p.size()));
  std::cout<<'|'<<radio.reads<<','<<radio.availabilityChecks<<'|';
  for(auto d:delays) std::cout<<d<<',';
  std::cout<<'|';
  for(auto e:gpioEvents) std::cout<<std::get<0>(e)<<std::get<1>(e)<<','<<std::get<2>(e)<<';';
  std::cout<<'|';for(auto pin:gpioReads)std::cout<<pin<<',';
  std::cout<<'|';for(auto a:EEPROM.updates) std::cout<<a<<','<<unsigned(EEPROM.data[a])<<';';
  std::cout<<'|';hexText(std::string(reinterpret_cast<const char*>(EEPROM.data.data()),EEPROM.data.size()));
  hexText(std::string(reinterpret_cast<const char*>(messageStore.message()),messageStore.messageLength()));
  std::cout<<playbackEngine.enabled()<<','<<outputController.logicalSignal()<<','<<messageStore.dotDuration()<<','<<messageStore.pauseDuration()<<','<<messageStore.followerEnabled()<<','<<Serial.rx.size()<<'\n';
  Serial.output.clear();radio.tx.clear();delays.clear();gpioEvents.clear();gpioReads.clear();EEPROM.clearLog();
}
static void queue(std::string s) { for(unsigned char c:s) Serial.rx.push_back(c); }
static void command(std::string s) {queue(s);loop();record("serial");}
static void incoming(Packet p) {radio.rx.push_back(p);loop();record("radio");}
static void cycle() {
  for(unsigned i=0;i<20000;i++) {
    loop();
    if(playbackEngine.state()==PlaybackEngine::State::MESSAGE_PAUSE) return;
    if(!playbackEngine.enabled()) return;
    advancePlaybackInterval();
  }
  assert(false);
}
static unsigned checks;
static void followerSerial() {
  if(++checks==4){queue(">1\r\n>0\n");serialAvailableHook=nullptr;}
}
static void followerRadio() {
  if(++checks==3) {radio.rx.push_back(radioControl(Type::FOLLOWER,1));radio.rx.push_back(radioControl(Type::FOLLOWER,0));radioAvailableHook=nullptr;}
}
int main(int argc,char**argv) {
  assert(argc==2);const std::string role=argv[1];
  pinInputs.fill(HIGH);pinWrites.fill(LOW);
  if(role=="standalone")pinInputs[Configuration::PIN_DISABLE_]=LOW;
  if(role=="slave")pinInputs[Configuration::PIN_XRMODE]=LOW;
  EEPROM.data.fill(0xA5);std::memcpy(EEPROM.data.data(),"E$5_ E",7);
  field(240,100);field(244,3000);field(248,1);
  setup();record("setup");
  if(role!="slave") {
    cycle();record("initial playback");
    command("ABCDE\r\n>0\r\n\r\n");
    command(">0\r\n");
    loop();record("service after editor");
    cycle();record("cycle after editor");
    mockMillis+=messageStore.pauseDuration();loop();checks=0;serialAvailableHook=followerSerial;cycle();record("mid-playback follower");
    for(std::string s:{"^1\n",">1\n","*s200\n","*p6000\n","*s99999999999\n","^0\r\n","^\r\n","\n","A\n\n",">2\n","\n"}) command(s);
    queue(std::string("X\0Y",3)+"\n\n");loop();record("clear after error");
    command("ABC\n\n");
    loop();record("service after commit");cycle();record("playback");
    // A held key takes over without waiting through the repetition pause.
    pinInputs[Configuration::PIN_BUTTON_]=LOW;
    loop();mockMillis+=5;loop();record("key takeover");
    pinInputs[Configuration::PIN_BUTTON_]=HIGH;queue("^0\n");loop();record("manual off");
  } else {
    cycle();record("initial playback");
    mockMillis+=messageStore.pauseDuration();loop();checks=0;radioAvailableHook=followerRadio;cycle();record("mid-playback follower");
    for(auto p:{radioControl(Type::MANUAL_SET,1),radioControl(Type::FOLLOWER,1),radioControl(Type::SPEED,200),radioControl(Type::PAUSE,6000),radioControl(Type::MANUAL_SET,2),radioControl(static_cast<Type>(99),0),radioControl(Type::MANUAL_SET,0)}) incoming(p);
    auto receive=[](std::vector<Packet> frames) {
      radio.rx.assign(frames.begin(),frames.end());
      while(!radio.rx.empty()) loop();
    };
    receive(messagePackets("HELLO"));record("valid message");
    auto partial=messagePackets("PARTIAL");partial.pop_back();
    receive(partial);mockMillis+=1000;loop();record("timeout");
    auto bad=messagePackets("INVALID");bad[1][2]=1;bad.pop_back();
    receive(bad);record("wrong fragment");
    receive(messagePackets(""));record("clear");
    receive(messagePackets("XYZ"));record("new message");
    radio.rx={radioControl(Type::FOLLOWER,0),radioControl(Type::MANUAL_SET,1)};loop();record("follower while playing");
    loop();record("manual takeover");
  }
}
