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
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs,pinWrites;
std::vector<uint32_t> delays;
using C=Configuration;
static unsigned cases=0;
static std::array<uint8_t,1024> before;
static std::string pending;
static size_t incoming;
static bool verifyPending=false;
static unsigned waits=0;

static void field(int offset,uint32_t value) {
  for(int i=0;i<4;i++) EEPROM.data[offset+i]=(value>>(8*i))&255;
}
static void clearTrace() {
  Serial.rx.clear();Serial.output.clear();radio.tx.clear();radio.rx.clear();
  delays.clear();gpioEvents.clear();gpioReads.clear();EEPROM.clearLog();serialAvailableHook=nullptr;
}
static void fixture(bool master) {
  pinInputs.fill(HIGH);selectConfiguration(master,true);serialConsole=SerialConsole();application=Application();
  EEPROM.data.fill(0xA5);memcpy(EEPROM.data.data(),"OLD",4);field(240,100);field(244,3000);field(248,1);
  bool initialized;assert(messageStore.begin(initialized)==nullptr&&!initialized);
  outputController.setOutput(false);outputController.setFollower(true);playbackEngine.setEnabled(false);
  clearTrace();before=EEPROM.data;verifyPending=false;waits=0;
}
static void enqueue(const std::string& s) {for(unsigned char b:s)Serial.rx.push_back(b);}
static void unchanged() {
  assert(EEPROM.data==before&&EEPROM.updates.empty());
  assert(messageStore.messageLength()==3&&memcmp(messageStore.message(),"OLD",4)==0);
  assert(radio.tx.empty()&&!outputController.logicalSignal()&&!playbackEngine.enabled());
}
static void feedOne() {
  if(!Serial.rx.empty())return;
  if(verifyPending) unchanged();
  assert(++waits<2000);
  if(incoming<pending.size())Serial.rx.push_back(pending[incoming++]);
  if(incoming==pending.size())serialAvailableHook=nullptr;
}
static void feed(std::string stream,size_t split,bool check=false) {
  pending=stream;incoming=split;verifyPending=check;enqueue(stream.substr(0,split));
  if(incoming<pending.size())serialAvailableHook=feedOne;
}
static void consumed() {assert(!serialConsole.available()&&Serial.rx.empty());}
static void committed(const std::string& expected,bool master) {
  assert(messageStore.messageLength()==expected.size()&&memcmp(messageStore.message(),expected.data(),expected.size())==0);
  assert(messageStore.message()[expected.size()]==0&&playbackEngine.enabled());
  auto want=before;
  std::copy(expected.begin(),expected.end(),want.begin());want[expected.size()]=0;
  assert(EEPROM.data==want&&EEPROM.updates.size()==expected.size()+1);
  assert((playbackEngine.state()==PlaybackEngine::State::IDLE)==expected.empty());
  if(expected.empty()) assert(!outputController.logicalSignal());
  if(master) {
    std::string transmitted;
    for(auto p:radio.tx) {assert(p[0]==RadioTransport::TOKEN_MESSAGE);for(int i=1;i<32&&p[i];i++)transmitted+=char(p[i]);}
    assert(transmitted==expected&&radio.tx.back()[1]==0);
  }else assert(radio.tx.empty());
}
static void editCase(bool master,const std::string& stream,const std::string& expected,bool invalid,bool truncated=false) {
  fixture(master);feed(stream,1,true);application.service();verifyPending=false;consumed();committed(expected,master);
  assert((Serial.output.find("Invalid message; entry cleared")!=std::string::npos)==invalid);
  assert((Serial.output.find("-- entry truncated to 63 characters")!=std::string::npos)==truncated);
  ++cases;
}
static void delimiters(bool master) {
  for(std::string eol:{"\n","\r","\r\n"}) {
    std::string stream="HELLO"+eol+"^1"+eol+">0"+eol+"*s10"+eol+eol;
    for(size_t split=1;split<=stream.size();split++) {
      fixture(master);feed(stream,split,true);
      // Every prefixed line inside the editor is literal, even with queued lines.
      application.service();verifyPending=false;consumed();committed("HELLO^1>0*s10",master);
      assert(messageStore.dotDuration()==100&&messageStore.followerEnabled());++cases;
    }
    // Exact line and total length boundaries.
    for(unsigned len:{1U,62U,63U,64U,65U,240U}) {
      std::string data(len,'A');
      if(len<=63)editCase(master,data+eol+eol,data,false);
      else editCase(master,"PREFIX"+eol+data+"^1"+eol+"NEW"+eol+eol,"PREFIX"+data.substr(0,63)+"NEW",false,true);
    }
    std::string a(63,'A'), b(63,'B'), c(63,'C'), d(50,'D');
    editCase(master,a+eol+b+eol+c+eol+d+eol+eol,a+b+c+d,false);
    editCase(master,a+eol+b+eol+c+eol+d+eol+"X"+eol+eol+"NEW"+eol+eol,"NEW",true);
    editCase(master,std::string("A\0B",3)+eol+"NEW"+eol+eol,"NEW",true);
    editCase(master,std::string(1,char(255))+eol+"NEW"+eol+eol,"NEW",true);
    editCase(master,"A"+eol+std::string(1,char(255))+eol+eol,std::string("A")+char(255),false);
  }
}
static void commands(bool master) {
  for(std::string eol:{"\n","\r","\r\n"})for(std::string invalid:std::vector<std::string>{
     "^00", "^1X", ">2", "*s", "*S100", "*p1.5", "*s4294967296", "*s1 ",std::string("^\0",2),std::string(">1\0",3),
     "^1"+std::string(62,'X')+"^1", "*s"+std::string(62,'0')+"1"}) {
    fixture(master);enqueue(invalid+eol+"^1"+eol);
    application.service();unchanged();assert(!Serial.output.empty());
    application.service();consumed();assert(outputController.logicalSignal()&&!playbackEngine.enabled());
    assert(EEPROM.updates.empty()&&radio.tx.size()==(master?1:0));
    ++cases;
  }
  for(std::string eol:{"\n","\r","\r\n"}) {
    fixture(master);enqueue("*s1"+eol+"0"+eol+eol);
    application.service();assert(messageStore.dotDuration()==1&&messageStore.messageLength()==3);
    auto settings=EEPROM.data;EEPROM.clearLog();radio.tx.clear();before=settings;
    application.service();consumed();committed("0",master);++cases;
    fixture(master);enqueue("*s"+std::string(60,'0')+"1"+eol);
    application.service();consumed();assert(messageStore.dotDuration()==1);
    assert(EEPROM.updates.size()==4);++cases;
  }
}
static unsigned heldChecks;
static void delayedEnd() {
  if(!Serial.rx.empty())return;
  unchanged();
  if(++heldChecks==20){Serial.rx.push_back('\r');serialAvailableHook=nullptr;}
}
static void splitCRLF(bool master) {
  fixture(master);enqueue("^1");heldChecks=0;serialAvailableHook=delayedEnd;
  application.service();assert(heldChecks==20&&outputController.logicalSignal()&&!playbackEngine.enabled());
  assert(Serial.rx.empty()); // CR alone completed the command without waiting for LF.
  auto tx=radio.tx;enqueue("\n");application.service();
  assert(Serial.rx.empty()&&outputController.logicalSignal()&&radio.tx==tx&&EEPROM.updates.empty());
  enqueue("\r\n");application.service();consumed();
  assert(messageStore.messageLength()==0&&!outputController.logicalSignal());++cases;
  fixture(master);enqueue("^1\r");application.service();enqueue("^0\r");application.service();consumed();
  assert(!outputController.logicalSignal()&&messageStore.messageLength()==3);++cases;
  fixture(master);enqueue(" \n\n");application.service();consumed();committed(" ",master);++cases;
}
static void truncation(bool master) {
  const std::string actual="#111111111111111111211111111311111111141111111151111111161111111117111111111811111111191111111110111111111111111111112";
  assert(actual.size()==118);
  const auto first=actual.substr(0,63), rest=actual.substr(63);
  for(std::string eol:{"\n","\r","\r\n"}) {
    std::string stream=actual+eol+rest+eol+eol;
    for(size_t split=1;split<=stream.size();split++) {
      fixture(master);feed(stream,split,true);application.service();verifyPending=false;consumed();committed(actual,master);
      std::string warning="-- entry truncated to 63 characters\n";
      auto pos=Serial.output.find(warning);
      assert(pos!=std::string::npos);
      assert(Serial.output.find(warning,pos+warning.size())==std::string::npos);
      assert(Serial.output.compare(pos+warning.size(),first.size()+3,first+"<\n\n")==0);
      assert(Serial.output.find("Invalid message; entry cleared")==std::string::npos);
      ++cases;
    }
    // Repeating a long line retains another 63-byte prefix, never its suffix.
    editCase(master,actual+eol+actual+eol+rest+eol+eol,first+first+rest,false,true);
    // The line may contain command-looking bytes while in the exclusive editor.
    std::string cmdLike="^1"+std::string(65,'Q')+">1";
    editCase(master,"TEXT"+eol+cmdLike+eol+eol,"TEXT"+cmdLike.substr(0,63),false,true);
    // Exactly 239 retained bytes remains staged till explicit commit.
    std::string a(63,'A'), b(63,'B'), c(50,'C');
    editCase(master,a+eol+b+eol+c+eol+actual+eol+eol,a+b+c+first,false,true);
    // 240 retained bytes is still a total-message overflow; never truncate the whole message.
    editCase(master,a+eol+b+eol+c+"C"+eol+actual+eol+eol+"NEW"+eol+eol,"NEW",true,false);
    // Embedded NUL is invalid even if positioned after the retained prefix.
    editCase(master,"OLDPREFIX"+eol+actual+std::string("\0",1)+eol+"NEW"+eol+eol,"NEW",true,false);
    editCase(master,std::string("\0",1)+eol+"NEW"+eol+eol,"NEW",true,false);
  }
}
struct PowerReset {};
static std::string expectedStaged;
static unsigned resetCases=0;
static void resetAfterInput() {
  if (!Serial.rx.empty()) return;
  assert(EEPROM.data==before&&EEPROM.updates.empty()&&radio.tx.empty());
  assert(messageStore.messageLength()==3&&memcmp(messageStore.message(),"OLD",4)==0);
  assert(messageStore.stagedLength()==expectedStaged.size());
  assert(memcmp(messageStore.stagedMessage(),expectedStaged.data(),expectedStaged.size())==0);
  throw PowerReset{};
}
static void testReset(bool master,unsigned bank,const std::string& input,const std::string& staged) {
  fixture(master);
  // Seed all four banks with distinct contents and valid settings.
  for(unsigned b=0;b<4;b++) {
    const unsigned off=b*256;
    EEPROM.data[off]='O';EEPROM.data[off+1]='L';EEPROM.data[off+2]='D';EEPROM.data[off+3]=0;
    field(off+240,100+b);field(off+244,3000);field(off+248,1);
  }
  selectConfiguration(master,true,bank);
  bool initialized;assert(messageStore.begin(initialized)==nullptr&&!initialized);
  clearTrace();before=EEPROM.data;expectedStaged=staged;
  enqueue(input);serialAvailableHook=resetAfterInput;
  try{application.service();assert(false&&"editing must remain blocked without a blank line");}catch(const PowerReset&){}
  // Simulate a clean power cycle: all application RAM state is reinitialized.
  serialAvailableHook=nullptr;Serial.rx.clear();Serial.output.clear();
  serialConsole=SerialConsole();messageStore=MessageStore();playbackEngine=PlaybackEngine();
  selectConfiguration(master,true,bank);
  assert(messageStore.begin(initialized)==nullptr&&!initialized);
  assert(EEPROM.data==before&&EEPROM.updates.empty()&&radio.tx.empty());
  assert(messageStore.stagedLength()==0&&messageStore.messageLength()==3&&memcmp(messageStore.message(),"OLD",4)==0);
  ++resetCases;
}
int main() {
  pinWrites.fill(LOW);pinInputs.fill(HIGH);adcRaw=1023;outputController.begin();manualControl.begin();
#ifdef _MORSER24_USE_PWM
  outputController.initPWM();
#endif
  std::string actual="#111111111111111111211111111311111111141111111151111111161111111117111111111811111111191111111110111111111111111111112";
  for(bool master:{false,true})for(unsigned bank=0;bank<4;bank++) {
    for(std::string end:{"\n","\r","\r\n"}) {
      testReset(master,bank,actual+end,actual.substr(0,63));
      testReset(master,bank,actual+end+actual.substr(63)+end,actual);
      // Reset before the line's delimiter, even when the line is overlong.
      testReset(master,bank,actual,"");
      testReset(master,bank,std::string("A\0B",3)+end,"");
      testReset(master,bank,"PREFIX"+end+std::string("A\0B",3)+end,"");
      std::string full=actual.substr(0,63)+actual.substr(0,63)+actual.substr(0,63)+actual.substr(0,50);
      std::string over=actual+end+actual+end+actual+end+actual+end;
      testReset(master,bank,over,full);
      testReset(master,bank,over+"^1"+end+"EXTRA"+end+std::string("\0",1)+end,full);
    }
  }
  std::cout<<resetCases<<" mid-entry reset cases passed, EEPROM unchanged across all banks.\n";
}