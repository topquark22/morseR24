#include "MessageStore.h"
#include "EEPROM.h"
#include "test_helpers.h"
#include <cassert>
#include <cstring>
#include <iostream>
SerialMock Serial;
EEPROMMock EEPROM;
std::array<int,22> pinInputs, pinWrites;
std::vector<uint32_t> delays;
using Stage=MessageStore::Stage;
static void field(int bank,int offset,uint32_t n) {
  for(int i=0;i<4;i++) EEPROM.data[bank*256+offset+i]=(n>>(8*i))&255;
}
static void fixture(int bank, int len, uint32_t dot=1234, uint32_t pause=98765, uint32_t follow=0) {
  EEPROM.data.fill(0xa5);
  int base=bank*256;
  for(int i=0;i<len;i++) EEPROM.data[base+i]='A'+i%26;
  if(len<240) EEPROM.data[base+len]=0;
  field(bank,0xf0,dot); field(bank,0xf4,pause); field(bank,0xf8,follow);
  EEPROM.clearLog();
}
static void load(MessageStore& store,bool init=false) {
  bool initialized=!init; assert(store.begin(initialized)==nullptr && initialized==init);
}
int main() {
  pinInputs.fill(HIGH);
  static_assert(MessageStore::MESSAGE_SIZE==240&&MessageStore::MAX_SERIAL_LENGTH==239,"legacy text capacities");
  for(int bank=0;bank<4;bank++) {
    selectConfiguration(false,true,bank);
    int base=bank*256;
    for(int len=0;len<=240;len++) {
      fixture(bank,len,1234,98765,bank%2);
      auto old=EEPROM.data;
      MessageStore s;
      load(s);
      assert(EEPROM.data==old&&EEPROM.updates.empty());
      for(int a:EEPROM.reads) assert(a>=base&&a<base+252);
      assert(s.messageLength()==len && s.message()[len]==0);
      assert(!memcmp(s.message(),old.data()+base,len));
      assert(s.dotDuration()==1234 && s.dashDuration()==3702 && s.spaceDuration()==7404 && s.pauseDuration()==98765 && s.followerEnabled()==bool(bank%2));
      std::string replacement(len,'X');
      s.beginStaging(len==240||len==0?Stage::RADIO:Stage::SERIAL_INPUT);
      assert(s.appendStaged(reinterpret_cast<const byte*>(replacement.data()),len));
      assert(s.stagedLength()==len && s.messageLength()==len && !memcmp(s.message(),old.data()+base,len));
      assert(EEPROM.updates.empty()&&EEPROM.data==old);
      assert(s.commitStaged());
      auto expected=old;
      for(int i=0;i<len;i++) expected[base+i]='X';
      if(len<240) expected[base+len]=0;
      assert(EEPROM.data==expected && EEPROM.updates.size()==size_t(len+(len<240)));
      assert(s.message()[len]==0 && !memcmp(s.message(),replacement.data(),len));
      assert(s.stagedLength()==0 && !s.commitStaged());
      EEPROM.clearLog();
      s.beginStaging(Stage::RADIO); assert(s.appendStaged(reinterpret_cast<const byte*>(replacement.data()),len)); assert(s.commitStaged());
      assert(EEPROM.writes.empty());
      EEPROM.clearLog(); load(s); assert(EEPROM.updates.empty() && s.messageLength()==len && !memcmp(s.message(),replacement.data(),len));
    }
    fixture(bank,5); EEPROM.data[base]=0xff;
    auto old=EEPROM.data;
    MessageStore s; load(s,true);
    std::vector<int> expectedOffsets;
    for(int i=240;i<252;i++) expectedOffsets.push_back(base+i);
    expectedOffsets.push_back(base);
    assert(EEPROM.updates==expectedOffsets);
    assert(s.messageLength()==0 && s.message()[0]==0 && s.dotDuration()==100 && s.pauseDuration()==3000 && !s.followerEnabled());
    assert(EEPROM.data[base]==0);
    for(int i=0;i<1024;i++) if(i!=base && (i<base+240||i>=base+252)) assert(EEPROM.data[i]==old[i]);
    EEPROM.clearLog(); load(s); assert(EEPROM.updates.empty());
    // Settings write exactly their own 4-byte fields.
    old=EEPROM.data;
    assert(s.setSpeed(200)); assert(s.setPause(4000)); assert(s.setFollow(1));
    auto expected=old;
    for(auto pair: {std::make_pair(240,200),std::make_pair(244,4000),std::make_pair(248,1)}) for(int i=0;i<4;i++) expected[base+pair.first+i]=(pair.second>>(8*i))&255;
    assert(EEPROM.data==expected && EEPROM.updates.size()==12);
    EEPROM.clearLog(); assert(!s.setSpeed(0)&&!s.setSpeed(401)&&!s.setPause(1999)&&!s.setPause(86400001)&&!s.setFollow(2)); assert(EEPROM.updates.empty()&&EEPROM.data==expected);
    // Failed or discarded edits preserve the committed text and never re-read EEPROM.
    fixture(bank,3); load(s); old=EEPROM.data; EEPROM.clearLog();
    auto append=[&](std::string str){return s.appendStaged(reinterpret_cast<const byte*>(str.data()),str.size());};
    auto unchanged=[&]{assert(s.messageLength()==3&&!memcmp(s.message(),"ABC",4)&&EEPROM.data==old&&EEPROM.updates.empty()&&EEPROM.reads.empty());};
    s.beginStaging(Stage::SERIAL_INPUT); assert(append("NEW")); unchanged(); s.discardStaged(); assert(!s.commitStaged()); unchanged();
    s.beginStaging(Stage::SERIAL_INPUT); assert(!s.commitStaged()); assert(append("NEW")); assert(!append(std::string("X\0Y",3))); assert(s.stagedLength()==0&&!s.commitStaged()); unchanged();
    for(auto stage:{Stage::SERIAL_INPUT,Stage::RADIO}) {
      s.beginStaging(stage); assert(!append(std::string(1,char(255)))); assert(!s.commitStaged()); unchanged();
      s.beginStaging(stage); assert(append("A")); assert(append(std::string(1,char(255)))); s.discardStaged(); unchanged();
      s.beginStaging(stage); assert(append(std::string(stage==Stage::RADIO?240:239,'Q'))); assert(!append("X")); assert(!s.commitStaged()); unchanged();
    }
    s.beginStaging(Stage::RADIO); assert(s.commitStaged()); assert(s.messageLength()==0 && EEPROM.updates==std::vector<int>{base});
    fixture(bank,8); load(s); old=EEPROM.data; EEPROM.clearLog(); s.beginStaging(Stage::SERIAL_INPUT); assert(append("NEW")); s.clearMessage();
    assert(s.messageLength()==0&&s.stagedLength()==0&&!s.commitStaged()&&EEPROM.updates==std::vector<int>{base}); old[base]=0; assert(EEPROM.data==old);
    for(auto tuple: {std::make_tuple(0U,1U,0U),std::make_tuple(UINT32_MAX/12+1,1U,0U),std::make_tuple(1U,0U,0U),std::make_tuple(1U,1U,2U)}) {
      fixture(bank,3,std::get<0>(tuple),std::get<1>(tuple),std::get<2>(tuple)); old=EEPROM.data;
      bool initialized; assert(s.begin(initialized)!=nullptr&&!initialized&&EEPROM.updates.empty()&&EEPROM.data==old);
    }
    for(uint32_t pause:{1U,UINT32_MAX}) {
      fixture(bank,240,UINT32_MAX/12,pause,1); load(s); assert(s.dotDuration()==UINT32_MAX/12&&s.pauseDuration()==pause&&EEPROM.updates.empty());
    }
  }
  std::cout<<"964 bank/length cases, settings, initialization, boundaries and staging/rollback checks passed; host sizeof(MessageStore)="<<sizeof(MessageStore)<<"\n";
}
