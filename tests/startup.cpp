#include "Application.h"
#include "Configuration.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "ManualControl.h"
#include "PlaybackEngine.h"
#include "SerialConsole.h"
#include "RadioTransport.h"
#include "test_helpers.h"
#define radio (*mockRadio)
#include "EEPROM.h"
#include <cassert>
#include <iostream>
#include <sys/wait.h>
#include <unistd.h>

SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs, pinWrites;
std::vector<uint32_t> delays;
void setup();
void loop();

using C=Configuration;
using R=C::Role;
static void field(int bank,int offset,uint32_t n) {
  for (int i=0;i<4;i++) EEPROM.data[bank*256+offset+i]=(n>>(8*i))&0xff;
}
static void oneCase(int mask) {
  const int jumpers[]={4,8,18,19,16,17,14,15};
  pinInputs.fill(HIGH);
  pinWrites.fill(-1);
  for(unsigned i=0;i<8;i++) pinInputs[jumpers[i]]=(mask>>i)&1;
  bool radioExpected=pinInputs[4], tx=pinInputs[8];
  int bank=2*!pinInputs[18]+!pinInputs[19];
  int power=2*pinInputs[14]+pinInputs[15], channel=40+10*pinInputs[16]+20*pinInputs[17];
  EEPROM.data.fill(0xA5);
  for(int b=0;b<4;b++) {
    EEPROM.data[b*256]='A'+b; EEPROM.data[b*256+1]=0;
    field(b,MessageStore::OFFSET_ADDR_SPEED,100+b);
    field(b,MessageStore::OFFSET_ADDR_PAUSE,3000+b);
    field(b,MessageStore::OFFSET_ADDR_FOLLOW,b%2);
  }
  auto before=EEPROM.data;
  setup();
  assert(pinWrites[5]==LOW && pinWrites[3]==HIGH);
  assert(EEPROM.updates.empty() && EEPROM.data==before);
  if(!radioExpected&&!tx) {
    assert(outputController.serviceFault() && radio.starts==0 && EEPROM.reads.empty());
    assert(Serial.output.find("Unsupported configuration: slave mode with radio disabled")!=std::string::npos);
    for(int p:jumpers) pinInputs[p]=!pinInputs[p];
    auto reads=gpioReads;
    loop();
    assert(outputController.serviceFault() && gpioReads==reads && radio.starts==0);
    return;
  }
  assert(!outputController.serviceFault());
  const std::vector<uint32_t> expectedDelays = !radioExpected ? std::vector<uint32_t>{} :
      tx ? std::vector<uint32_t>{100} : std::vector<uint32_t>{100,100,100};
  assert(delays==expectedDelays);
  const std::vector<bool> expectedFollower = !radioExpected ? std::vector<bool>{} :
      tx ? std::vector<bool>{true} : std::vector<bool>{true,false,true};
  assert(delayFollowerLevels==expectedFollower && phases.size()==expectedDelays.size());
  for(size_t i=0;i<phases.size();i++) {
    assert(!std::get<0>(phases[i]) && std::get<1>(phases[i])==expectedFollower[i]);
  }
  assert(pinWrites[C::PIN_OUT2]==LOW && pinWrites[C::PIN_RED]==LOW);
  assert(configuration.role()==(radioExpected?(tx?R::MASTER:R::SLAVE):R::STANDALONE));
  assert(configuration.msgBankId()==bank && configuration.msgBankAddr()==bank*256);
  assert(messageStore.messageLength()==1 && messageStore.message()[0]=='A'+bank && messageStore.message()[1]==0);
  assert(messageStore.dotDuration()==100+bank && messageStore.pauseDuration()==3000+bank && messageStore.followerEnabled()==(bank%2));
  outputController.setOutput(true); assert(pinWrites[Configuration::PIN_OUT2]==bool(bank%2)); outputController.setOutput(false);
  for(int addr:EEPROM.reads) assert(addr>=bank*256 && addr<(bank+1)*256);
  if(radioExpected) {
    assert(radio.starts==1 && radio.pipes==1 && radio.selectedChannel==channel && radio.selectedPower==power);
    assert(radio.selectedAddress==0x600DFF2440ULL+bank && radio.listening==!tx);
    assert(radio.ackSets==1 && !radio.autoAck && radio.retrySets==1 && radio.retryCount==0);
    assert(Serial.output.find(tx?"Configured as master":"Configured as slave")!=std::string::npos);
  } else {
    assert(radio.starts==0 && Serial.output.find("Configured as standalone")!=std::string::npos);
  }
  // Physical jumper changes do not affect the integration's role, bank, or radio settings.
  for(int p:jumpers) pinInputs[p]=!pinInputs[p];
  gpioReads.clear();
  EEPROM.clearLog();
  playbackEngine.setEnabled(false);
  loop();
  assert(configuration.role()==(radioExpected?(tx?R::MASTER:R::SLAVE):R::STANDALONE));
  assert(configuration.msgBankId()==bank && configuration.msgBankAddr()==bank*256);
  if(radioExpected) assert(radio.selectedChannel==channel && radio.selectedPower==power && radio.selectedAddress==0x600DFF2440ULL+bank);
  for(int p:gpioReads) assert(p==6);
  // An explicit save still goes to the old bank, regardless of physical changes.
  assert(application.setSpeed(200, Application::Source::RADIO_PACKET));
  for(int addr:EEPROM.updates) assert(addr>=bank*256+MessageStore::OFFSET_ADDR_SPEED && addr<bank*256+MessageStore::OFFSET_ADDR_SPEED+4);
  for(int addr=0;addr<1024;addr++) if(addr<bank*256+MessageStore::OFFSET_ADDR_SPEED||addr>=bank*256+MessageStore::OFFSET_ADDR_SPEED+4) assert(EEPROM.data[addr]==before[addr]);
  assert(radio.starts==(radioExpected?1:0));
}

static void startupKey(R role,bool early,bool late) {
  pinInputs.fill(HIGH);pinWrites.fill(LOW);
  if(role==R::STANDALONE) pinInputs[C::PIN_DISABLE_]=LOW;
  if(role==R::SLAVE) pinInputs[C::PIN_XRMODE]=LOW;
  pinInputs[C::PIN_BUTTON_]=early?LOW:HIGH;
  EEPROM.data.fill(0xFF);
  eepromUpdateHook=late?+[]{pinInputs[C::PIN_BUTTON_]=LOW;}: +[]{pinInputs[C::PIN_BUTTON_]=HIGH;};
  setup();
  eepromUpdateHook=nullptr;
  assert(application.localKeyActive()&&!playbackEngine.enabled());
  assert(outputController.logicalSignal()==late&&pinWrites[C::PIN_OUT_]==(late?LOW:HIGH));
  assert(radio.tx.size()==(role==R::MASTER?1:0));
  if(role==R::MASTER) assert(packetType(radio.tx[0])==Type::MANUAL_SET&&controlValue(radio.tx[0])==late);
  if(role==R::SLAVE) assert(radio.listening);
  mockMillis+=10;loop();
  assert(application.localKeyActive()&&radio.tx.size()==(role==R::MASTER?1:0));
}

int main() {
  for(int mask=0;mask<256;mask++) {
    pid_t pid=fork(); assert(pid>=0);
    if(pid==0){ oneCase(mask); _Exit(0); }
    int status; assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
  }
  for(R role:{R::MASTER,R::SLAVE,R::STANDALONE}) for(int state:{1,2,3}) {
    pid_t pid=fork(); assert(pid>=0);
    if(pid==0){ startupKey(role,state&1,state&2); _Exit(0); }
    int status; assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
  }
  std::cout<<"256 complete startup configurations, all banks, runtime jumper changes and 9 startup key cases passed\n";
}
