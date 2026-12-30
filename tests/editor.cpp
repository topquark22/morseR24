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
#include <cassert>
#include <cstring>
#include <iostream>
#include <sys/wait.h>
#include <unistd.h>

SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs, pinWrites;
std::vector<uint32_t> delays;
void setup();
void loop();

static std::vector<std::string> lines;
static size_t nextLine, lastOutput;
static std::array<uint8_t,1024> before;
static void enqueue(const std::string& s) {
  for(unsigned char b:s) Serial.rx.push_back(b);
  Serial.rx.push_back('\n');
}
static void hook() {
  if(!Serial.rx.empty() || Serial.output.size()==lastOutput) return;
  // Inject the next line only after the editor has printed its prompt.
  assert(Serial.output.size()>=2 && Serial.output.compare(Serial.output.size()-2,2,"> ")==0);
  assert(nextLine<lines.size());
  assert(!playbackEngine.enabled() && pinWrites[Configuration::PIN_OUT_]==HIGH && pinWrites[Configuration::PIN_OUT]==LOW);
  assert(messageStore.messageLength()==3 && !memcmp(messageStore.message(),"OLD",4));
  assert(EEPROM.updates.empty() && EEPROM.data==before && radio.tx.empty());
  lastOutput=Serial.output.size();
  enqueue(lines[nextLine++]);
  if(nextLine==lines.size()) serialAvailableHook=nullptr;
}
static void run(bool master, std::vector<std::string> input, const std::string& expected, bool rejected) {
  pinInputs.fill(HIGH); pinWrites.fill(LOW);
  pinInputs[Configuration::PIN_DISABLE_]=master?HIGH:LOW;
  EEPROM.data.fill(0xa5); memcpy(EEPROM.data.data(),"OLD",4);
  auto field=[](int offset,uint32_t n){for(int i=0;i<4;i++) EEPROM.data[offset+i]=(n>>(8*i))&255;};
  field(240,100); field(244,3000); field(248,1);
  setup(); assert(!outputController.serviceFault());
  enqueue("^1"); loop(); assert(!playbackEngine.enabled() && pinWrites[Configuration::PIN_OUT_]==LOW);
  EEPROM.clearLog(); radio.tx.clear(); Serial.output.clear();
  before=EEPROM.data; lines=input; nextLine=1; lastOutput=0;
  enqueue(lines[0]); serialAvailableHook=hook; loop();
  assert(nextLine==lines.size() && playbackEngine.enabled());
  size_t prompts=0;
  for(size_t pos=0;(pos=Serial.output.find("\n> \n",pos))!=std::string::npos;pos+=4) ++prompts;
  assert(prompts==lines.size()-1);
  assert(messageStore.messageLength()==expected.size() && !memcmp(messageStore.message(),expected.c_str(),expected.size()+1));
  assert(EEPROM.updates.size()==expected.size()+1);
  auto after=before; memcpy(after.data(),expected.c_str(),expected.size()+1); assert(EEPROM.data==after);
  assert((Serial.output.find("Invalid message; entry cleared")!=std::string::npos)==rejected);
  assert(master? !radio.tx.empty():radio.tx.empty());
  if(master) {
    std::string transmitted;
    for(auto p:radio.tx) {
      assert(p[0]==RadioTransport::TOKEN_MESSAGE);
      for(int i=1;i<32&&p[i];i++) transmitted.push_back(p[i]);
    }
    assert(transmitted==expected && radio.tx.back()[1]==0);
  }
}
template<class F> static void separate(F f) {
  auto pid=fork(); assert(pid>=0);
  if(pid==0){f(); _Exit(0);}
  int status; assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
}
int main() {
  std::string a(60,'A'), b(60,'B'), c(60,'C'), d(59,'D');
  for(bool master:{false,true}) {
    separate([&]{run(master,{"PREFIX",std::string("A\0B",3),"NEW",""},"NEW",true);});
    separate([&]{run(master,{std::string(1,char(255)),"NEW",""},"NEW",true);});
    separate([&]{run(master,{"PREFIX",std::string("A\0B",3),""},"",true);});
    separate([&]{run(master,{std::string(1,char(255)),""},"",true);});
    separate([&]{run(master,{a,b,c,d,"X","NEW",""},a+b+c+d,false);});
    separate([&]{run(master,{a,b,c,d,""},a+b+c+d,false);});
  }
  std::cout<<"12 master/standalone staging cases: invalid input, overflow, retry, exact serial capacity and explicit commit passed\n";
}
