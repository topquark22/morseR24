#include "Application.h"
#include "Configuration.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "PlaybackEngine.h"
#include "SerialConsole.h"
#include "RadioTransport.h"
#include "ManualControl.h"
#include "EEPROM.h"
#include "test_helpers.h"
#include <cassert>
#include <cstring>
#include <iostream>
#include <vector>
#include <string>
#define radio (*mockRadio)
SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs,pinWrites;
std::vector<uint32_t> delays;
using RT=RadioTransport;
static void field(int offset,uint32_t v) {
  for(int i=0;i<4;i++) EEPROM.data[offset+i]=(v>>(8*i))&255;
}
static void stage(std::string message) {
  messageStore.beginStaging(MessageStore::Stage::RADIO);
  assert(messageStore.appendStaged(reinterpret_cast<const byte*>(message.data()),message.size()));
  assert(messageStore.commitStaged());
}
static void fixture(bool master) {
  pinInputs.fill(HIGH);pinWrites.fill(LOW);
  selectConfiguration(true,master);
  application=Application();serialConsole=SerialConsole();
  EEPROM.data.fill(0xA5);std::memcpy(EEPROM.data.data(),"OLD",4);
  field(240,100);field(244,3000);field(248,0);
  bool initialized;assert(messageStore.begin(initialized)==nullptr&&!initialized);
  outputController.setErrorIndicator(false);outputController.setOutput(false);
  playbackEngine.setEnabled(true);radio.tx.clear();radio.rx.clear();Serial.rx.clear();Serial.output.clear();
  EEPROM.clearLog();delays.clear();
}
static void testEndToEnd() {
  for(size_t n=0;n<=240;n++) {
    fixture(true);
    std::string expected;
    for(size_t i=0;i<n;i++) expected+=char(1+(i*37+n)%254);
    stage(expected);
    radioTransport.transmitMessage();
    auto packets=radio.tx;
    const size_t dataPackets=(n+30)/31;
    assert(packets.size()==dataPackets+1);
    unsigned empty=0;
    for(size_t i=0;i<packets.size();i++) {
      auto p=packets[i];
      assert(p[0]==RT::TOKEN_MESSAGE);
      if(p[1]==0) {++empty;assert(i==packets.size()-1);}
    }
    assert(empty==1);
    fixture(false);
    for(auto p:packets) radio.rx.push_back(p);
    application.service();
    assert(messageStore.messageLength()==n);
    assert(std::memcmp(messageStore.message(),expected.data(),n)==0);
    assert(radio.rx.empty()&&!radioTransport.available());
    auto prior=EEPROM.data;
    EEPROM.clearLog();
    application.service();
    application.service();
    assert(messageStore.messageLength()==n&&EEPROM.data==prior&&EEPROM.updates.empty());
    assert(std::memcmp(messageStore.message(),expected.data(),n)==0);
  }
  std::cout<<"All 241 message lengths: exactly one empty terminator, successful reception and stable EEPROM after subsequent playback, including explicit clear\n";
}

int main() {
  testEndToEnd();
}
