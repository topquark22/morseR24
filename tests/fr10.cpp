#include <cassert>
#include <iostream>
#include <cstring>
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

using Packet=RF24::Packet;
static void field(int offset, uint32_t v) {
  for(int i=0;i<4;i++) EEPROM.data[configuration.msgBankAddr()+offset+i]=(v>>(8*i))&0xff;
}
static void initialized(uint32_t dot=100, uint32_t pause=3000, uint32_t follower=1) {
  EEPROM.data.fill(0xA5); EEPROM.data[0]='O'; EEPROM.data[1]='K'; EEPROM.data[2]=0;
  field(MessageStore::OFFSET_ADDR_SPEED,dot); field(MessageStore::OFFSET_ADDR_PAUSE,pause); field(MessageStore::OFFSET_ADDR_FOLLOW,follower);
  EEPROM.clearLog(); pinInputs.fill(HIGH); pinWrites.fill(-1); Serial.output.clear();
  mockMillis=UINT32_MAX-100; delays.clear(); gpioEvents.clear(); adcRaw=1023;
}
static void indicator(bool on) {
  assert(pinWrites[Configuration::PIN_RED]==on&&pinWrites[Configuration::PIN_OUT2]==on);
}
static void off() {
  assert(pinWrites[Configuration::PIN_OUT]==LOW&&pinWrites[Configuration::PIN_OUT_]==HIGH);
}
static int occurrences(const std::string& text,const std::string& find) {
  int count=0; size_t pos=0;
  while((pos=text.find(find,pos))!=std::string::npos) { ++count; pos+=find.size(); }
  return count;
}
static void validateFault(bool blink, const std::string& diagnostic, const std::array<uint8_t,1024>& before) {
  off(); indicator(true); assert(!playbackEngine.enabled() && outputController.serviceFault());
  assert(EEPROM.data==before&&EEPROM.updates.empty());
  assert(occurrences(Serial.output,"FAULT: ")==1&&Serial.output.find(diagnostic)!=std::string::npos);
  assert(Serial.output.find("Configured as")==std::string::npos);
  // Even if the configuration or radio becomes healthy, service only the fault.
  int starts=radio.starts, checks=radio.checks, rates=radio.rates, avail=radio.availabilityChecks, reads=radio.reads;
  size_t tx=radio.tx.size(), delayCount=delays.size();
  Serial.rx={'^','1','\n'}; radio.rx.push_back(Packet{}); pinInputs.fill(HIGH);
  radio.beginOK=radio.connected=radio.rateOK=true;
  mockMillis+=249; loop(); off(); indicator(true);
  mockMillis+=1; loop(); off(); indicator(!blink);
  mockMillis+=249; loop(); off(); indicator(!blink);
  mockMillis+=1; loop(); off(); indicator(true);
  // Ignore stale ON requests even if called directly during a fault.
  outputController.setOutput(true); off(); indicator(true);
  application.enterFault(F("second cause should not be printed")); assert(outputController.serviceFault());
  assert(occurrences(Serial.output,"FAULT: ")==1);
  assert(Serial.rx.size()==3&&radio.rx.size()==1);
  assert(radio.starts==starts&&radio.checks==checks&&radio.rates==rates&&radio.availabilityChecks==avail&&radio.reads==reads&&radio.tx.size()==tx);
  assert(radio.ackSets==0&&radio.retrySets==0);
  assert(delays.size()==delayCount&&EEPROM.updates.empty()&&EEPROM.data==before);
}
template<class F> static void isolated(F f) {
  pid_t pid=fork(); assert(pid>=0);
  if(pid==0) { f(); std::_Exit(0); }
  int status; assert(waitpid(pid,&status,0)==pid&&WIFEXITED(status)&&WEXITSTATUS(status)==0);
}
static void faultCases() {
  isolated([]{
    initialized(); pinInputs[Configuration::PIN_DISABLE_]=LOW; pinInputs[Configuration::PIN_XRMODE]=LOW;
    auto before=EEPROM.data; setup();
    assert(radio.starts==0 && EEPROM.reads.empty());
    validateFault(false,"Unsupported configuration",before);
  });
  for(uint32_t dot:{0U,UINT32_MAX/12+1,UINT32_MAX}) isolated([=]{
    initialized(dot); auto before=EEPROM.data; setup();
    assert(radio.starts==0); validateFault(true,"Invalid EEPROM dot duration",before);
  });
  isolated([]{
    initialized(100,0); auto before=EEPROM.data; setup();
    assert(radio.starts==0); validateFault(true,"Invalid EEPROM pause duration",before);
  });
  for(uint32_t follow:{2U,256U,UINT32_MAX}) isolated([=]{
    initialized(100,3000,follow); auto before=EEPROM.data; setup();
    assert(radio.starts==0); validateFault(true,"Invalid EEPROM follower setting",before);
  });
  isolated([]{
    initialized(); radio.beginOK=false; auto before=EEPROM.data; setup();
    assert(radio.starts==1&&radio.checks==0&&radio.rates==0&&radio.pipes==0&&delays.empty());
    validateFault(true,"Radio initialization failed",before);
  });
  isolated([]{
    initialized(); radio.connected=false; auto before=EEPROM.data; setup();
    assert(radio.starts==1&&radio.checks==1&&radio.rates==0&&radio.pipes==0&&delays.empty());
    validateFault(true,"Radio not connected",before);
  });
  isolated([]{
    initialized(); radio.rateOK=false; auto before=EEPROM.data; setup();
    assert(radio.starts==1&&radio.checks==1&&radio.rates==1&&radio.powerSets==0&&radio.pipes==0&&delays.empty());
    validateFault(true,"Radio data rate configuration failed",before);
  });
}
static void runtimeCases() {
  initialized(); pinInputs[Configuration::PIN_XRMODE]=LOW; setup();
  assert(!outputController.serviceFault()&&radio.starts==1&&radio.checks==1&&radio.rates==1&&radio.pipes==1);
  assert(radio.ackSets==1&&!radio.autoAck&&radio.retrySets==1&&radio.retryCount==0);
  assert(Serial.output.find("Radio starting as device ID 0x600DFF2440")!=std::string::npos);
  assert(Serial.output.find("Configured as slave")!=std::string::npos);
  auto prior=EEPROM.data;
  playbackEngine.setEnabled(false); outputController.setOutput(true); EEPROM.clearLog();
  for(auto p:{radioControl(Type::MANUAL_SET,2),radioControl(Type::MANUAL_SET,256),radioControl(Type::FOLLOWER,2),radioControl(Type::FOLLOWER,256),radioControl(Type::SPEED,UINT32_MAX/12+1),radioControl(Type::PAUSE,0),radioControl(static_cast<Type>(99),0)}) {
    radio.rx.push_back(p); loop();
    assert(!outputController.serviceFault() && !playbackEngine.enabled() && pinWrites[Configuration::PIN_OUT_]==LOW);
    assert(EEPROM.updates.empty()&&EEPROM.data==prior&&messageStore.followerEnabled()&&messageStore.dotDuration()==100&&messageStore.pauseDuration()==3000);
  }
  // Even a valid packet cannot shorten the error pulse; normal service expires it across rollover.
  mockMillis+=500;
  radio.rx.push_back(radioControl(Type::MANUAL_SET,0)); loop(); off(); indicator(true);
  radio.rx.push_back(radioControl(static_cast<Type>(99),0)); loop(); off(); indicator(true);
  mockMillis+=499; loop(); off(); indicator(true);
  ++mockMillis; loop(); off(); indicator(false);
  assert(!outputController.serviceFault()&&!playbackEngine.enabled());
  assert(EEPROM.data==prior&&EEPROM.updates.empty());
  // Invalid/incomplete active message transaction: old text survives, signal OFF, no persistent fault.
  auto invalidReceive=[&](std::vector<Packet> frames) {
    outputController.setOutput(true); playbackEngine.setEnabled(false); EEPROM.clearLog(); radio.rx.clear();
    for(auto p:frames) radio.rx.push_back(p);
    while(!radio.rx.empty()) loop();
    if(messageStore.stagedLength()) {mockMillis+=1000;loop();}
    assert(!outputController.serviceFault()&&!playbackEngine.enabled());
    off(); indicator(true);
    assert(messageStore.messageLength()==2&&messageStore.message()[0]=='O'&&messageStore.message()[1]=='K'&&messageStore.message()[2]==0);
    assert(EEPROM.updates.empty()&&EEPROM.data==prior);
    mockMillis+=999; loop(); off(); indicator(true);
    ++mockMillis; loop(); off(); indicator(false);
    assert(!playbackEngine.enabled()&&!outputController.serviceFault());
    assert(EEPROM.updates.empty()&&EEPROM.data==prior&&radio.tx.empty());
  };
  auto partial=messagePackets("PARTIAL");partial.pop_back();
  invalidReceive(partial);
  auto wrong=messagePackets("PARTIAL");wrong[1][2]=1;
  invalidReceive(wrong);
  auto invalid=messagePackets("A");invalid[1][3]=0xff;
  invalidReceive(invalid);
  auto corrupt=messagePackets("ABC");corrupt[1][3]='X';
  invalidReceive(corrupt);
  // A valid full-area transaction is still accepted; no write to adjacent fields.
  for(auto p:messagePackets(std::string(240,'A'))) radio.rx.push_back(p);
  EEPROM.clearLog(); while(!radio.rx.empty()) loop();
  assert(!outputController.serviceFault()&&playbackEngine.enabled()&&messageStore.messageLength()==240&&messageStore.message()[240]==0);
  for(int i=0;i<240;i++) assert(EEPROM.data[i]=='A');
  for(int i=240;i<1024;i++) assert(EEPROM.data[i]==prior[i]);
  // Transmission failure is reported without turning a missing ACK into a hardware fault.
  selectConfiguration(true,true); radio.txOK=false; radio.tx.clear(); Serial.output.clear();
  radioTransport.transmitMessage();
  assert(radio.tx.size()==1 && Serial.output.find("Radio TX failed")!=std::string::npos&&!outputController.serviceFault());
  radio.tx.clear(); radioTransport.transmitControl(Type::SPEED,100);
  assert(radio.tx.size()==1&&!outputController.serviceFault());
  radio.txOK=true; radio.tx.clear(); radioTransport.transmitControl(Type::SPEED,100);
  assert(radio.tx.size()==1&&!outputController.serviceFault());
  // A local TX failure on a disconnected chip is a persistent Application fault.
  radio.txOK=false;radio.connected=false;radio.tx.clear();
  application.setManualOutput(true);
  assert(radio.tx.size()==1&&outputController.faultActive()&&!outputController.logicalSignal()&&!playbackEngine.enabled());
  const auto attempts=radio.tx.size();const auto reads=radio.reads;
  application.service();mockMillis+=1000;application.service();
  assert(radio.tx.size()==attempts&&radio.reads==reads);
}
int main(int argc,char**) {
  if(argc>1) {
    initialized(); auto before=EEPROM.data; setup();
    assert(radio.starts==0);
    validateFault(false,"Invalid radio",before);
    return 0;
  }
  faultCases();
  isolated([]{
    initialized(); setup();
    assert(!outputController.serviceFault() && radio.starts==1 && radio.pipes==1);
    assert(radio.ackSets==1 && !radio.autoAck && radio.retrySets==1 && radio.retryCount==0);
    assert(Serial.output.find("Configured as master")!=std::string::npos);
  });
  isolated([]{
    initialized(100,UINT32_MAX,1); pinInputs[Configuration::PIN_DISABLE_]=LOW; radio.beginOK=false;
    EEPROM.data[0]='?'; EEPROM.data[1]=0xff;
    for(int i=2;i<240;i++) EEPROM.data[i]='!';
    auto before=EEPROM.data; setup();
    assert(radio.ackSets==0&&radio.retrySets==0);
    assert(!outputController.serviceFault()&&radio.starts==0&&messageStore.messageLength()==240&&messageStore.message()[240]==0&&messageStore.message()[1]==0xff);
    assert(EEPROM.data==before&&EEPROM.updates.empty()); off();
  });
  isolated([]{
    initialized(); EEPROM.data.fill(0xff); EEPROM.clearLog(); pinInputs[Configuration::PIN_DISABLE_]=LOW; setup();
    assert(!outputController.serviceFault()&&messageStore.messageLength()==0&&messageStore.dotDuration()==100&&messageStore.pauseDuration()==3000&&!messageStore.followerEnabled());
    for(int i=256;i<1024;i++) assert(EEPROM.data[i]==0xff);
  });
  runtimeCases();
  std::cout<<"Startup faults, rollover, EEPROM preservation, RF error recovery and TX diagnostics passed\n";
}
