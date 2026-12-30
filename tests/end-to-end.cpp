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
static void fixture(bool master,uint32_t dot=100,uint32_t pause=3000) {
  pinInputs.fill(HIGH);pinWrites.fill(LOW);
  selectConfiguration(true,master);
  application=Application();serialConsole=SerialConsole();
  EEPROM.data.fill(0xA5);std::memcpy(EEPROM.data.data(),"OLD",4);
  field(240,dot);field(244,pause);field(248,0);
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
    assert(packets==messagePackets(expected));
    assert(delays==std::vector<uint32_t>(packets.size()-1,10));
    fixture(false);
    auto old=EEPROM.data;
    for(size_t i=0;i<packets.size();i++) {
      radio.rx.push_back(packets[i]);
      application.service();
      if(i+1<packets.size()) {
        assert(EEPROM.data==old&&EEPROM.updates.empty());
        assert(!playbackEngine.enabled()&&!outputController.logicalSignal());
      }
    }
    assert(delays.empty());
    assert(messageStore.messageLength()==n);
    assert(std::memcmp(messageStore.message(),expected.data(),n)==0);
    assert(radio.rx.empty());
    auto prior=EEPROM.data;
    EEPROM.clearLog();
    application.service();
    application.service();
    assert(messageStore.messageLength()==n&&EEPROM.data==prior&&EEPROM.updates.empty());
    assert(std::memcmp(messageStore.message(),expected.data(),n)==0);
  }
  std::cout<<"All 241 message lengths: indexed fragments, verified END, atomic reception and stable EEPROM after subsequent playback, including explicit clear\n";
}

static void testIndependentSettings() {
  // A missed earlier setting must not make the next valid command invalid.
  fixture(true,100,6000);
  for(char c:std::string("*s300\n")) Serial.rx.push_back(c);
  application.service();
  assert(messageStore.dotDuration()==300&&radio.tx.size()==1);
  auto speed=radio.tx.front();
  fixture(false,100,1000);
  radio.rx.push_back(speed);application.service();
  assert(messageStore.dotDuration()==300&&messageStore.pauseDuration()==1000);
  assert(EEPROM.data[240]==44&&EEPROM.data[241]==1&&EEPROM.updates.size()==4);
  assert(pinWrites[Configuration::PIN_RED]==LOW&&radio.rx.empty()&&radio.tx.empty());

  fixture(true,100,3000);
  for(char c:std::string("*p1\n")) Serial.rx.push_back(c);
  application.service();
  assert(messageStore.pauseDuration()==1&&radio.tx.size()==1);
  auto pause=radio.tx.front();
  fixture(false,1000,3000);
  radio.rx.push_back(pause);application.service();
  assert(messageStore.dotDuration()==1000&&messageStore.pauseDuration()==1);
  assert(EEPROM.data[244]==1&&EEPROM.data[245]==0&&EEPROM.updates.size()==4);
  assert(pinWrites[Configuration::PIN_RED]==LOW&&radio.rx.empty()&&radio.tx.empty());
  std::cout<<"Independent master/slave timing commands passed\n";
}

int main() {
  testEndToEnd();
  testIndependentSettings();
}
