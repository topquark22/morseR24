#include <cassert>
#include <iostream>
#include <cstring>
#include <algorithm>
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
#ifdef _MORSER24_USE_PWM
#include <GPIOUtils.h>
#endif
SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs, pinWrites;
std::vector<uint32_t> delays;
void setup();
static void field(int offset, uint32_t v) {
  for(int i=0;i<4;i++) EEPROM.data[configuration.msgBankAddr()+offset+i]=(v>>(8*i))&0xff;
}
static uint32_t field(int offset) {
  uint32_t v=0; for(int i=0;i<4;i++) v|=(uint32_t)EEPROM.data[configuration.msgBankAddr()+offset+i]<<(8*i);
  return v;
}
static int findEvent(char type,int pin,int val) {
  auto it=std::find(gpioEvents.begin(),gpioEvents.end(),std::make_tuple(type,pin,val));
  return it==gpioEvents.end()?-1:(int)(it-gpioEvents.begin());
}
static void mapping(bool s, bool f, bool e, int q) {
#ifdef _MORSER24_USE_PWM
  assert(pinWrites[Configuration::PIN_OUT]==(s?q:0));
#else
  assert(pinWrites[Configuration::PIN_OUT]==(s?HIGH:LOW));
#endif
  assert(pinWrites[Configuration::PIN_OUT_]==!s);
  assert(pinWrites[Configuration::PIN_OUT2]==(e||(s&&f)));
  assert(pinWrites[Configuration::PIN_RED]==e);
}
static void assertOnlyFollowerWrite() {
  assert(gpioEvents.size()==1 && std::get<0>(gpioEvents[0])=='D' && std::get<1>(gpioEvents[0])==Configuration::PIN_OUT2);
}
int main() {
  EEPROM.data.fill(0xA5); EEPROM.data[0]=0;
  field(MessageStore::OFFSET_ADDR_SPEED,100); field(MessageStore::OFFSET_ADDR_PAUSE,3000); field(MessageStore::OFFSET_ADDR_FOLLOW,0);
  EEPROM.clearLog();
  adcRaw=1023; adcReads=0;
  pinInputs.fill(HIGH); pinInputs[Configuration::PIN_DISABLE_]=LOW;
  pinWrites.fill(-1); gpioEvents.clear(); setup();
  mapping(false,false,false,255);
  assert(EEPROM.updates.empty() && radio.starts==0);
  for(int p:{Configuration::PIN_OUT,Configuration::PIN_OUT_,Configuration::PIN_OUT2,Configuration::PIN_RED}) {
    int preload=findEvent('D',p,p==Configuration::PIN_OUT_?HIGH:LOW);
    int mode=findEvent('M',p,OUTPUT);
    assert(preload>=0&&mode>preload);
  }
  for(auto e:gpioEvents) {
    if(std::get<1>(e)==21) assert(std::get<0>(e)=='R');
  }
#ifdef _MORSER24_USE_PWM
  assert(adcReads==2);
  // Verify every raw ADC scaling value from the actual GPIOUtils 2.4.4 header.
  for(unsigned i=0;i<1024;i++) assert(adcToU8(i)==(i*255U+511U)/1023U);
  adcRaw=512; outputController.initPWM(); assert(outputController.getPWM()==128);
  adcRaw=513; mockMillis+=10; outputController.servicePWM(); assert(outputController.getPWM()==128);
  adcRaw=514; mockMillis+=10; outputController.servicePWM(); assert(outputController.getPWM()==128);
  adcRaw=517; mockMillis+=10; outputController.servicePWM(); assert(outputController.getPWM()==129);
  adcRaw=2; mockMillis+=10; outputController.servicePWM(); assert(outputController.getPWM()==0);
  adcRaw=1021; mockMillis+=10; outputController.servicePWM(); assert(outputController.getPWM()==255);
  adcRaw=0; mockMillis+=10; outputController.servicePWM(); assert(outputController.getPWM()==0);
  adcRaw=1023; mockMillis+=10; outputController.servicePWM(); assert(outputController.getPWM()==255);
#else
  assert(adcReads==0);
#endif
  int cases=0;
  for(int q:{0,1,127,254,255}) {
#ifdef _MORSER24_USE_PWM
    // Choose an ADC count mapping to this Q, outside endpoint snap where applicable.
    for(adcRaw=0;adcRaw<1024;adcRaw++) {
      if(adcToU8(adcRaw)==q && (q==0||q==255||(adcRaw>2&&adcRaw<1021))) break;
    }
    outputController.initPWM(); assert(outputController.getPWM()==q);
#endif
    for(bool s:{false,true}) for(bool f:{false,true}) for(bool e:{false,true}) {
      application.setFollow(f, Application::Source::RADIO_PACKET); outputController.setErrorIndicator(e); gpioEvents.clear(); EEPROM.clearLog();
      const int samplesBefore=adcReads;
      outputController.setOutput(s);
      mapping(s,f,e,q);
      assert(EEPROM.updates.empty());
#ifdef _MORSER24_USE_PWM
      int primary=findEvent('A',Configuration::PIN_OUT,s?q:0);
      assert(adcReads==samplesBefore); // Signal edges use the cached PWM duty.
#else
      int primary=findEvent('D',Configuration::PIN_OUT,s?HIGH:LOW);
      assert(adcReads==samplesBefore);
#endif
      int inverse=findEvent('D',Configuration::PIN_OUT_,s?LOW:HIGH);
      assert(primary>=0&&inverse>=0);
      assert(s?inverse<primary:primary<inverse);
      ++cases;
    }
  }
  // Follower setting immediately changes D7 while ON, without affecting D5/D3.
  outputController.setErrorIndicator(false); application.setFollow(true, Application::Source::RADIO_PACKET);
#ifdef _MORSER24_USE_PWM
  adcRaw=1023; outputController.initPWM();
#endif
  outputController.setOutput(true); mapping(true,true,false,255);
  EEPROM.clearLog(); gpioEvents.clear();
  eepromUpdateHook=[] { assert(pinWrites[Configuration::PIN_OUT2]==LOW && pinWrites[Configuration::PIN_OUT_]==LOW); };
  application.setFollow(false, Application::Source::RADIO_PACKET); eepromUpdateHook=nullptr; assertOnlyFollowerWrite();
  mapping(true,false,false,255);
  assert(field(MessageStore::OFFSET_ADDR_FOLLOW)==0&&EEPROM.updates.size()==4);
  EEPROM.clearLog(); gpioEvents.clear();
  eepromUpdateHook=[] { assert(pinWrites[Configuration::PIN_OUT2]==HIGH && pinWrites[Configuration::PIN_OUT_]==LOW); };
  application.setFollow(true, Application::Source::RADIO_PACKET); eepromUpdateHook=nullptr; assertOnlyFollowerWrite();
  mapping(true,true,false,255); assert(field(MessageStore::OFFSET_ADDR_FOLLOW)==1);
  // Correctly restore live follower when error clears; follower disabled also overrides correctly.
  outputController.setErrorIndicator(true); mapping(true,true,true,255);
  outputController.setErrorIndicator(false); mapping(true,true,false,255);
  outputController.setErrorIndicator(true); application.setFollow(false, Application::Source::RADIO_PACKET); mapping(true,false,true,255);
  outputController.setOutput(false); mapping(false,false,true,255);
  outputController.setErrorIndicator(false); mapping(false,false,false,255);
  // Informational blink neither overwrites an error nor drives D7.
  application.setFollow(true, Application::Source::RADIO_PACKET); outputController.setOutput(true); outputController.setErrorIndicator(false);
  gpioEvents.clear(); outputController.blinkRedLED(100); mapping(true,true,false,255);
  for(auto e:gpioEvents) assert(std::get<1>(e)==Configuration::PIN_RED);
  outputController.setErrorIndicator(true); gpioEvents.clear(); outputController.blinkRedLED(100); mapping(true,true,true,255);
  for(auto e:gpioEvents) assert(std::get<1>(e)==Configuration::PIN_RED);
  outputController.setErrorIndicator(false);
  // EEPROM load reflects current signal and does not persist the setting.
  field(MessageStore::OFFSET_ADDR_FOLLOW,0); EEPROM.clearLog(); bool initialized; assert(messageStore.begin(initialized)==nullptr && !initialized); outputController.setFollower(messageStore.followerEnabled()); outputController.setOutput(true);
  mapping(true,false,false,255); assert(EEPROM.updates.empty());
  // Both console and radio setting commands use the same immediate follower mapping.
  selectConfiguration(true,true); radio.tx.clear(); Serial.rx={'>' ,'1','\r','\n'};
  application.service(); mapping(true,true,false,255);
  assert(radio.tx.size()==1&&radio.tx[0][0]==RadioTransport::TOKEN_FOLLOWER&&radio.tx[0][4]==1);
  Serial.rx={'>' ,'0','\r','\n'}; application.service(); mapping(true,false,false,255);
  assert(radio.tx.size()==2&&radio.tx[1][0]==RadioTransport::TOKEN_FOLLOWER&&radio.tx[1][4]==0);
  selectConfiguration(true,false); playbackEngine.setEnabled(false);
  RF24::Packet p{}; p[0]=RadioTransport::TOKEN_FOLLOWER; p[4]=1; radio.rx.push_back(p);
  application.service(); mapping(true,true,false,255);
  p[4]=0; radio.rx.push_back(p); application.service(); mapping(true,false,false,255);
  // Manual code key uses the configured follower and never rewrites it.
  for(bool f:{false,true}) {
    application.setFollow(f, Application::Source::RADIO_PACKET); outputController.setErrorIndicator(false); EEPROM.clearLog(); radio.tx.clear();
    selectConfiguration(true,true); pinInputs[Configuration::PIN_BUTTON_]=LOW;
    application=Application();application.service();
    mapping(true,f,false,255);
    assert(messageStore.followerEnabled()==f&&EEPROM.updates.empty());
    assert(radio.tx.size()==1&&radio.tx[0][0]==RadioTransport::TOKEN_MANUAL);
    Serial.rx.clear();
  }
  outputController.setOutput(false);
#ifndef _MORSER24_USE_PWM
  assert(adcReads==0);
#endif
  std::cout<<cases<<" output combinations; startup, ADC, follower, status, console/radio and manual checks passed\n";
}
