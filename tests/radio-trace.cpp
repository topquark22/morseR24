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
#include <iomanip>
#include <vector>
#include <string>

#define radio (*mockRadio)
SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs,pinWrites;
std::vector<uint32_t> delays;
using Packet=RF24::Packet;
static void sendMessage(){radioTransport.transmitMessage();}
static void sendControl(Type token,uint32_t value){radioTransport.transmitControl(token,value);}
static int attempt=0, failAt=-1;
static void onWrite(){radio.txOK=(++attempt!=failAt);}
static void field(int offset,uint32_t v) {
  for(int i=0;i<4;i++) EEPROM.data[offset+i]=(v>>(8*i))&255;
}
static void stage(std::string message) {
  messageStore.beginStaging(MessageStore::Stage::RADIO);
  assert(messageStore.appendStaged(reinterpret_cast<const byte*>(message.data()),message.size()));
  assert(messageStore.commitStaged());
}
static void resetTrace(int fail) {
  radio.tx.clear();Serial.output.clear();delays.clear();gpioEvents.clear();
  EEPROM.clearLog();attempt=0;failAt=fail;radio.txOK=true;
  playbackEngine.setEnabled(false);radioWriteHook=onWrite;
}
static void report() {
  assert(!playbackEngine.enabled());
  assert(EEPROM.updates.empty()&&gpioEvents.empty());
  for(auto p:radio.tx) {
    for(auto b:p) std::cout<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(b);
    std::cout<<';';
  }
  std::cout<<std::dec<<'|';
  for(auto d:delays) std::cout<<d<<',';
  std::cout<<'|';
  for(unsigned char c:Serial.output) std::cout<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(c);
  std::cout<<std::dec<<'\n';
}
int main() {
  pinInputs.fill(HIGH);pinWrites.fill(LOW);selectConfiguration(true,true);
  EEPROM.data.fill(0xA5);EEPROM.data[0]=0;field(240,100);field(244,3000);field(248,0);
  bool initialized;assert(messageStore.begin(initialized)==nullptr&&!initialized);
  for(unsigned n=0;n<=240;n++) {
    std::string message;
    for(unsigned j=0;j<n;j++) message+=char(1+(j*37+n)%254);
    stage(message);
    // Every possible transmitted fragment failure as well as a successful send.
    const int count=(n+28)/29+2;
    for(int failure=-1;failure<=count;failure++) {
      resetTrace(failure);sendMessage();report();
      for(Type token:{Type::MANUAL_SET,Type::SPEED,Type::PAUSE,Type::FOLLOWER}) for(uint32_t value:{0U,1U,0x01020304U,0xFFFFFFFFU}) {
        resetTrace(-1);sendControl(token,value);report();
      }
    }
  }
  // Standalone transport never accesses RF24.
  selectConfiguration(false,true);resetTrace(-1);sendMessage();sendControl(Type::MANUAL_SET,1);report();
}
