#include <cassert>
#include <cstring>
#include <iostream>
#include <sys/wait.h>
#include <unistd.h>
#include "Application.h"
#include "Configuration.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "ManualControl.h"
#include "PlaybackEngine.h"
#include "SerialConsole.h"
#include "RadioTransport.h"
#define radio (*mockRadio)
#include "test_helpers.h"
#include "EEPROM.h"
SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs, pinWrites;
std::vector<uint32_t> delays;
void setup();
void loop();

static void field(int offset, uint32_t v) {
  for (int i=0;i<4;i++) EEPROM.data[offset+i]=(v>>(8*i))&0xff;
}
static void init(bool master) {
  pinInputs.fill(HIGH);
  pinWrites.fill(LOW);
  pinInputs[Configuration::PIN_DISABLE_] = master ? HIGH : LOW;
  EEPROM.data.fill(0xFF);
  EEPROM.data[0]='E'; EEPROM.data[1]=0;
  field(MessageStore::OFFSET_ADDR_SPEED,100); field(MessageStore::OFFSET_ADDR_PAUSE,3000); field(MessageStore::OFFSET_ADDR_FOLLOW,1);
  setup();
  assert(!outputController.serviceFault());
  EEPROM.clearLog();
  radio.tx.clear();
  Serial.output.clear();
}
static void enqueue(const std::string& s) {
  for (unsigned char c : s) Serial.rx.push_back(c);
}
static void command(const std::string& s) {
  enqueue(s+"\n"); loop();
}
static void off() {
  assert(pinWrites[Configuration::PIN_OUT_] == HIGH);
  assert(pinWrites[Configuration::PIN_OUT] == LOW);
  assert(pinWrites[Configuration::PIN_OUT2] == LOW);
}
static void manualOn() {
  command("^1");
  assert(!playbackEngine.enabled() && pinWrites[Configuration::PIN_OUT_] == LOW && pinWrites[Configuration::PIN_OUT] != LOW);
  assert(messageStore.followerEnabled() && pinWrites[Configuration::PIN_OUT2] == HIGH);
}
static bool editorChecked = false;
static void editorHook() {
  if (Serial.rx.empty() && Serial.output.find("<\n\n") != std::string::npos) {
    assert(!editorChecked);
    off();
    assert(EEPROM.updates.empty() && EEPROM.data[0] == 'E' && EEPROM.data[1] == 0);
    assert(radio.tx.empty());
    assert(messageStore.messageLength()==1 && messageStore.message()[0]=='E');
    assert(std::memcmp(messageStore.stagedMessage(),"NEW",4)==0);
    editorChecked = true;
    serialAvailableHook = nullptr;
    enqueue("\n");
  }
}
template<class F> void separate(F f) {
  pid_t pid=fork(); assert(pid>=0);
  if (pid==0) { f(); std::cout.flush(); _Exit(0); }
  int status=0;
  assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
}
int main() {
  for (bool master : {false,true}) {
    separate([=]{
      init(master); manualOn();
      radio.tx.clear(); EEPROM.clearLog();
      eepromUpdateHook = off; radioWriteHook = off;
      command("");
      assert(messageStore.messageLength()==0 && playbackEngine.enabled() && EEPROM.data[0]==0 && !EEPROM.updates.empty());
      off();
      assert(master ? !radio.tx.empty() : radio.tx.empty());
      for (const auto& p : radio.tx) assert(p[0]==RadioTransport::TOKEN_MESSAGE && p[1]==0);
      loop(); off();
    });
    separate([=]{
      init(master); manualOn();
      radio.tx.clear(); EEPROM.clearLog(); Serial.output.clear();
      eepromUpdateHook = off; radioWriteHook = off;
      serialAvailableHook = editorHook;
      enqueue("NEW\n"); loop();
      assert(editorChecked && messageStore.messageLength()==3 && playbackEngine.enabled());
      assert(std::memcmp(messageStore.message(),"NEW",4)==0 && EEPROM.data[0]=='N' && EEPROM.data[3]==0);
      off();
      assert(master ? radio.tx.size()==2 : radio.tx.empty());
      for (const auto& p : radio.tx) assert(p[0]==RadioTransport::TOKEN_MESSAGE);
      loop(); off();  // first loop clears messageChanged
      gpioEvents.clear(); loop(); assert(outputController.logicalSignal());
      bool played=false;
      for (auto e : gpioEvents) if (e==std::make_tuple('D',int(Configuration::PIN_OUT_),LOW)) played=true;
      assert(played);
    });
    separate([=]{
      init(master); manualOn();
      command("*s150"); assert(messageStore.dotDuration()==150 && pinWrites[Configuration::PIN_OUT_]==LOW && !playbackEngine.enabled());
      command("*p2000"); assert(messageStore.pauseDuration()==2000 && pinWrites[Configuration::PIN_OUT_]==LOW && !playbackEngine.enabled());
      command(">0"); assert(!messageStore.followerEnabled() && pinWrites[Configuration::PIN_OUT_]==LOW && pinWrites[Configuration::PIN_OUT2]==LOW);
      command(">1"); assert(messageStore.followerEnabled() && pinWrites[Configuration::PIN_OUT_]==LOW && pinWrites[Configuration::PIN_OUT2]==HIGH);
      command("^0"); off(); assert(!playbackEngine.enabled());
    });
  }
  std::cout<<"Six master/standalone clear, editor, persistence, radio and manual command cases passed\n";
}
