#include "Application.h"
#include "Configuration.h"
#include "ManualControl.h"
#include "MessageStore.h"
#include "OutputController.h"
#include "PlaybackEngine.h"
#include "RadioTransport.h"
#include "SerialConsole.h"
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
using C=Configuration;
using Role=C::Role;
using Packet=RF24::Packet;
static unsigned cases=0;

static void field(int offset,uint32_t value) {
  for(int i=0;i<4;i++) EEPROM.data[offset+i]=(value>>(8*i))&255;
}

static void fixture(Role role,uint32_t now=0,bool empty=false) {
  radioTransport.cancelReceive();
  mockMillis=now;
  application=Application();
  serialConsole=SerialConsole();
  Serial=SerialMock();
  pinInputs.fill(HIGH);pinWrites.fill(LOW);
  manualControl.begin();
  selectConfiguration(role!=Role::STANDALONE,role!=Role::SLAVE);
  EEPROM.data.fill(0xA5);EEPROM.data[0]=empty?0:'E';EEPROM.data[1]=0;
  field(240,100);field(244,3000);field(248,0);
  bool initialized;assert(messageStore.begin(initialized)==nullptr&&!initialized);
  outputController=OutputController();
  outputController.begin();
#ifdef _MORSER24_USE_PWM
  outputController.initPWM();
#endif
  outputController.setFollower(false);
  playbackEngine.begin();
  Serial.output.clear();
  radio.tx.clear();radio.rx.clear();radio.txOK=true;radio.connected=true;
  EEPROM.clearLog();delays.clear();gpioEvents.clear();
  radioWriteHook=nullptr;radioAvailableHook=nullptr;
  serialAvailableHook=nullptr;eepromUpdateHook=nullptr;
}

static void advance(uint32_t ms) {
  mockMillis+=ms;
  application.service();
}

static void command(const std::string& text) {
  for(char c:text) Serial.rx.push_back(c);
  Serial.rx.push_back('\n');
  application.service();
}

static void receive(Packet p) {
  radio.rx.push_back(p);
  application.service();
  assert(radio.rx.empty()&&radio.tx.empty());
}

static void receive(Type type,uint32_t value) {
  receive(radioControl(type,value));
}

static void signal(bool on) {
  assert(outputController.logicalSignal()==on);
  assert(pinWrites[C::PIN_OUT_]==!on);
}

static void manualSignal(bool on) {
  signal(on);
  assert(!playbackEngine.enabled());
}

static void key(int level) {
  pinInputs[C::PIN_BUTTON_]=level;
  application.service();advance(5);
}

static void packets(std::initializer_list<Packet> expected) {
  assert(radio.tx==std::vector<Packet>(expected));
  radio.tx.clear();
}

static void masterRefresh() {
  for(bool keyMode:{false,true}) for(uint32_t start:{0U,UINT32_MAX-50}) {
    fixture(Role::MASTER,start);
    const auto prior=EEPROM.data;
    if(keyMode) key(LOW);else command("^1");
    manualSignal(true);packets({radioControl(Type::MANUAL_SET,1)});
    advance(99);packets({});
    advance(1);packets({radioControl(Type::MANUAL_REFRESH,1)});
    advance(10100);packets({radioControl(Type::MANUAL_REFRESH,1)});
    application.service();packets({});
    // A deliberate state change at a due refresh replaces it.
    if(keyMode) {
      advance(95);packets({});
      pinInputs[C::PIN_BUTTON_]=HIGH;application.service();
      packets({});advance(5);
    } else {
      advance(99);packets({});
      ++mockMillis;command("^0");
    }
    manualSignal(false);packets({radioControl(Type::MANUAL_SET,0)});
    advance(99);packets({});
    advance(1);packets({radioControl(Type::MANUAL_REFRESH,0)});
    // Repeated explicit OFF remains a SET and resets the timer.
    command("^0");packets({radioControl(Type::MANUAL_SET,0)});
    advance(50);command(">1");packets({radioControl(Type::FOLLOWER,1)});
    advance(49);packets({});
    advance(1);packets({radioControl(Type::MANUAL_REFRESH,0)});
    assert(EEPROM.data[0]==prior[0]&&delays.empty()&&Serial.rx.empty());
    ++cases;
  }

  for(Role role:{Role::MASTER,Role::STANDALONE}) for(bool empty:{false,true}) for(bool on:{false,true}) {
    fixture(role,0,empty);
    command(on?"^1":"^0");radio.tx.clear();
    advance(99);
    radioWriteHook=[] {assert(!outputController.logicalSignal());};
    command("^");radioWriteHook=nullptr;
    auto expected=std::vector<Packet>{};
    if(role==Role::MASTER&&on) expected.push_back(radioControl(Type::MANUAL_SET,0));
    if(role==Role::MASTER&&empty) {
      auto frames=messagePackets("");
      expected.insert(expected.end(),frames.begin(),frames.end());
    }
    assert(radio.tx==expected&&playbackEngine.enabled());
    radio.tx.clear();
    advance(2999);assert(radio.tx.empty());
    advance(1);
    if(role==Role::MASTER&&!empty) assert(radio.tx==messagePackets("E"));
    else assert(radio.tx.empty());
    ++cases;
  }

  // Editor is exclusive even when refresh is already due.
  fixture(Role::MASTER);
  command("^1");radio.tx.clear();
  mockMillis+=100;
  Serial.rx={'N'};
  serialAvailableHook=[] {
    if(!Serial.rx.empty())return;
    assert(!outputController.logicalSignal()&&radio.tx.empty());
    mockMillis+=60000;
    Serial.rx={'\n','\n'};serialAvailableHook=nullptr;
  };
  application.service();
  assert(radio.tx==messagePackets("N"));
  radio.tx.clear();advance(60000);assert(radio.tx.empty());++cases;

  // A failed local write does not retry, queue, or restart the mode.
  fixture(Role::MASTER);
  radio.txOK=false;command("^1");
  manualSignal(true);packets({radioControl(Type::MANUAL_SET,1)});
  advance(99);packets({});
  radio.txOK=true;advance(1);packets({radioControl(Type::MANUAL_REFRESH,1)});
  radio.txOK=false;radio.connected=false;
  advance(100);packets({radioControl(Type::MANUAL_REFRESH,1)});
  assert(outputController.faultActive());manualSignal(false);
  advance(60000);packets({});++cases;

  // A synchronous setting save can overrun several refresh intervals.
  fixture(Role::MASTER);
  command("^1");packets({radioControl(Type::MANUAL_SET,1)});
  advance(80);
  eepromUpdateHook=[] {mockMillis+=500;eepromUpdateHook=nullptr;};
  command("*s150");packets({radioControl(Type::SPEED,150),radioControl(Type::MANUAL_REFRESH,1)});
  manualSignal(true);assert(messageStore.dotDuration()==150);
  application.service();advance(99);packets({});
  advance(1);packets({radioControl(Type::MANUAL_REFRESH,1)});++cases;

  // A reset cannot restore manual ownership or cause a stale refresh.
  fixture(Role::MASTER);
  command("^1");packets({radioControl(Type::MANUAL_SET,1)});
  fixture(Role::MASTER);
  advance(60000);packets({});assert(playbackEngine.enabled());++cases;

  fixture(Role::STANDALONE);
  command("^1");advance(60000);manualSignal(true);packets({});
  command("^0");advance(60000);manualSignal(false);packets({});++cases;
}

static void manualDiagnostics() {
  for (int txSpace : {0, 47, 48, 64}) {
    fixture(Role::SLAVE, 0, true);
    const auto prior = EEPROM.data;
    Serial.txSpace = txSpace;
    const std::string on = txSpace >= 48 ? "\n-- Turning output on\n" : "";
    const std::string off = txSpace >= 48 ? "\n-- Turning output off\n" : "";
    receive(Type::MANUAL_REFRESH, 1);
    assert(playbackEngine.enabled() && Serial.output.empty());
    receive(Type::MANUAL_REFRESH, 0);
    manualSignal(false);
    assert(Serial.output.empty());
    receive(Type::MANUAL_SET, 1);
    manualSignal(true);
    assert(Serial.output == on);
    advance(100);
    receive(Type::MANUAL_REFRESH, 1);
    manualSignal(true);
    assert(Serial.output == on);
    receive(Type::MANUAL_SET, 1);
    manualSignal(true);
    assert(Serial.output == on + on);
    // Recover a missed OFF silently; a late ON refresh stays silent and OFF.
    receive(Type::MANUAL_REFRESH, 0);
    manualSignal(false);
    receive(Type::MANUAL_REFRESH, 1);
    manualSignal(false);
    assert(Serial.output == on + on);
    receive(Type::MANUAL_SET, 0);
    manualSignal(false);
    assert(Serial.output == on + on + off);
    receive(Type::MANUAL_REFRESH, 0);
    manualSignal(false);
    assert(Serial.output == on + on + off);
    receive(Type::MANUAL_SET, 0);
    manualSignal(false);
    assert(Serial.output == on + on + off + off);
    assert(EEPROM.data == prior && EEPROM.updates.empty() && radio.tx.empty() && delays.empty());
    ++cases;
  }
}

static void slaveTimeout() {
  for(uint32_t start:{0U,UINT32_MAX-50,UINT32_MAX-60000}) {
    fixture(Role::SLAVE,start);
    auto prior=EEPROM.data;
    receive(Type::MANUAL_SET,1);manualSignal(true);
    // Refresh maintains ON without touching output/ADC or EEPROM.
    for(unsigned i=0;i<650;i++) {
      mockMillis+=100;gpioEvents.clear();receive(Type::MANUAL_REFRESH,1);
      manualSignal(true);assert(gpioEvents.empty()&&EEPROM.updates.empty());
    }
    advance(59999);manualSignal(true);
    // At expiry, a queued ON refresh cannot renew the assertion.
    ++mockMillis;receive(Type::MANUAL_REFRESH,1);
    manualSignal(false);assert(pinWrites[C::PIN_RED]==HIGH);
    assert(Serial.output=="\n-- Turning output on\nRemote manual-control timeout\n");
    advance(1);receive(Type::MANUAL_REFRESH,1);manualSignal(false);
    advance(998);assert(pinWrites[C::PIN_RED]==HIGH);
    advance(1);assert(pinWrites[C::PIN_RED]==LOW);
    advance(60000);manualSignal(false);
    assert(Serial.output=="\n-- Turning output on\nRemote manual-control timeout\n"&&EEPROM.data==prior&&EEPROM.updates.empty());
    receive(Type::MANUAL_SET,1);manualSignal(true); // explicit recovery without OFF
    advance(59999);manualSignal(true);
    receive(Type::MANUAL_SET,1); // identical explicit SET is a fresh command
    advance(59999);manualSignal(true);
    advance(2);manualSignal(false);
    // Deliberate complete message also recovers without an intervening OFF.
    for(auto p:messagePackets("E")) receive(p);
    assert(playbackEngine.enabled());signal(true);
    assert(EEPROM.data==prior&&delays.empty());++cases;
  }

  // An ON refresh alone never stops playback, asserts remote output or restores it after reset.
  fixture(Role::SLAVE,0,true);
  receive(Type::MANUAL_REFRESH,1);assert(playbackEngine.enabled());signal(false);
  advance(60001);assert(playbackEngine.enabled()&&Serial.output.empty());
  receive(Type::MANUAL_REFRESH,0);manualSignal(false); // missed SET OFF
  receive(Type::MANUAL_REFRESH,1);manualSignal(false);
  advance(60001);manualSignal(false);assert(Serial.output.empty());
  receive(Type::MANUAL_SET,1);manualSignal(true);
  receive(Type::MANUAL_REFRESH,0);manualSignal(false);
  receive(Type::MANUAL_REFRESH,1);manualSignal(false);
  advance(60001);assert(Serial.output=="\n-- Turning output on\n");++cases;

  // Ignore unrelated or malformed frames, but continue applying valid settings.
  fixture(Role::SLAVE);
  receive(Type::MANUAL_SET,1);advance(59000);
  receive(Type::SPEED,150);receive(Type::PAUSE,2000);receive(Type::FOLLOWER,1);
  receive(Type::MANUAL_SET,2);receive(Type::MANUAL_REFRESH,2);
  receive(Packet{});
  advance(999);manualSignal(true);
  advance(1);manualSignal(false);
  assert(messageStore.dotDuration()==150&&messageStore.pauseDuration()==2000&&messageStore.followerEnabled());
  assert(Serial.output.find("Remote manual-control timeout\n")!=std::string::npos);
  ++cases;

  // Deadline reached while assessing RX availability.
  fixture(Role::SLAVE);
  receive(Type::MANUAL_SET,1);advance(59999);
  radioAvailableHook=[] {++mockMillis;radioAvailableHook=nullptr;};
  receive(Type::MANUAL_REFRESH,1);manualSignal(false);
  assert(Serial.output=="\n-- Turning output on\nRemote manual-control timeout\n");++cases;

  // Deadline reached during a synchronous setting save.
  fixture(Role::SLAVE);
  receive(Type::MANUAL_SET,1);advance(59999);
  eepromUpdateHook=[] {++mockMillis;eepromUpdateHook=nullptr;};
  receive(Type::SPEED,150);manualSignal(false);
  assert(messageStore.dotDuration()==150&&Serial.output.find("Remote manual-control timeout\n")!=std::string::npos);
  ++cases;

  // Blocked serial diagnostics must not delay deassertion.
  fixture(Role::SLAVE);
  Serial.txSpace=0;receive(Type::MANUAL_SET,1);
  advance(60000);manualSignal(false);assert(pinWrites[C::PIN_RED]==HIGH&&Serial.output.empty());
  Serial.txSpace=64;advance(1000);assert(pinWrites[C::PIN_RED]==LOW&&Serial.output.empty());++cases;
}

static void slavePriority() {
  for(bool manualOn:{false,true}) {
    fixture(Role::SLAVE);
    receive(Type::MANUAL_SET,manualOn);
    if(manualOn) {
      advance(59999);manualSignal(true);
    }
    auto frames=messagePackets("NEW");
    receive(frames[0]);manualSignal(false);
    receive(Type::MANUAL_REFRESH,1);receive(Type::MANUAL_REFRESH,0);
    receive(frames[1]);assert(messageStore.stagedLength()==3);
    receive(frames.back());assert(playbackEngine.enabled());
    assert(messageStore.messageLength()==3&&std::memcmp(messageStore.message(),"NEW",3)==0);
    advance(60000);assert(playbackEngine.enabled()&&Serial.output.find("Remote manual-control timeout")==std::string::npos);
    ++cases;
  }
  fixture(Role::SLAVE);
  receive(Type::MANUAL_SET,1);
  auto frames=messagePackets("NEW");
  receive(frames[0]);receive(frames[1]);advance(1000);
  manualSignal(false);receive(Type::MANUAL_REFRESH,1);manualSignal(false);
  receive(Type::MANUAL_REFRESH,0);manualSignal(false);
  receive(Type::MANUAL_SET,1);manualSignal(true);++cases;

  // Local key wins over a simultaneous expiry and ignores all queued radio frames.
  fixture(Role::SLAVE);
  receive(Type::MANUAL_SET,1);advance(59995);
  pinInputs[C::PIN_BUTTON_]=LOW;application.service();
  radio.rx.push_back(radioControl(Type::MANUAL_SET,0));
  auto reads=radio.reads;
  advance(5);assert(application.localKeyActive());manualSignal(true);
  advance(100000);manualSignal(true);assert(radio.reads==reads&&radio.rx.size()==1);
  key(HIGH);manualSignal(false);advance(100000);manualSignal(false);
  assert(Serial.output.find("Remote manual-control timeout")==std::string::npos&&radio.tx.empty());++cases;

  // Reset clears remote ownership and timers, but preserves committed EEPROM.
  fixture(Role::SLAVE);
  receive(Type::MANUAL_SET,1);advance(100);
  const auto stored=EEPROM.data;const auto now=mockMillis;
  application=Application();outputController=OutputController();outputController.begin();playbackEngine.begin();
  mockMillis=now;
  receive(Type::MANUAL_REFRESH,1);assert(playbackEngine.enabled()&&EEPROM.data==stored);
  advance(60000);assert(playbackEngine.enabled()&&Serial.output.find("Remote manual-control timeout")==std::string::npos);++cases;
}

int main() {
  masterRefresh();manualDiagnostics();slaveTimeout();slavePriority();
  std::cout<<cases<<" remote manual refresh, watchdog, loss, rollover, fault and mode-priority cases passed\n";
}
