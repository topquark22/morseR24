#include "Encoder.h"
#include <cassert>
#include <iostream>
#include <string>
#include <vector>
using K=Encoder::Kind;
using Event=Encoder::Event;
struct Sequence {
  std::vector<int> phases;
  std::vector<uint8_t> chars, invalid;
  unsigned switches=0;
};

static void push(Sequence& result,int signedUnits) {
  auto& p=result.phases;
  if(!p.empty() && ((p.back()>0)==(signedUnits>0))) p.back()+=signedUnits;
  else p.push_back(signedUnits);
}

static Sequence collect(Encoder& e) {
  Sequence out;
  for(unsigned step=0;step<5000;step++) {
    auto oldOffset=e.offset();
    bool ready=e.atCharacterBoundary();
    bool next=e.hasNextCharacter();
    Event event=e.next();
    switch(event.kind) {
      case K::END_OF_MESSAGE:
        assert(ready&&!next&&e.offset()==oldOffset);
        return out;
      case K::MODE_SWITCH:
      case K::DATA_CHARACTER:
      case K::INVALID_CHARACTER:
        assert(ready&&next&&e.offset()==oldOffset+1);
        out.chars.push_back(event.value);
        if(event.kind==K::MODE_SWITCH) {assert(e.atCharacterBoundary()); out.switches++;}
        else assert(!e.atCharacterBoundary());
        if(event.kind==K::INVALID_CHARACTER) out.invalid.push_back(event.value);
        break;
      case K::MARK:
      case K::SPACE:
        assert(!ready&&!next&&e.offset()==oldOffset&&event.value>0&&event.value<=12);
        if(event.kind==K::MARK) assert(event.value==1||event.value==3);
        push(out,event.kind==K::MARK?event.value:-int(event.value));
        break;
    }
  }
  assert(false&&"unbounded encoder progress");return out;
}
static Sequence encode(std::string s) {
  assert(s.size()<=255);
  Encoder e; e.begin(reinterpret_cast<const uint8_t*>(s.data()),s.size());
  return collect(e);
}
static std::vector<int> pattern(const std::string& marks,int trailing) {
  std::vector<int> p;
  for(char c:marks) {
    p.push_back(c=='-'?3:1);
    p.push_back(-1);
  }
  p.back()=-trailing;
  return p;
}
static void check(std::string s,std::vector<int> p) {
  auto seq=encode(s);
  assert(seq.invalid.empty()&&seq.phases==p&&seq.chars.size()==s.size());
  for(size_t i=0;i<s.size();i++) assert(seq.chars[i]==uint8_t(s[i]));
}
int main() {
  const std::string alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,?/@";
  const std::vector<std::string> expected={
    ".-","-...","-.-.","-..",".","..-.","--.","....","..",".---","-.-",".-..","--","-.","---",".--.","--.-",".-.","...","-","..-","...-",".--","-..-","-.--","--..",
    "-----",".----","..---","...--","....-",".....","-....","--...","---..","----.",
    ".-.-.-","--..--","..--..","-..-.",".--.-."
  };
  assert(alphabet.size()==41&&expected.size()==41);
  for(size_t i=0;i<alphabet.size();i++) {
    char c=alphabet[i];
    check(std::string(1,c),pattern(expected[i],3));
    if(c>='A'&&c<='Z') check(std::string(1,char(c+'a'-'A')),pattern(expected[i],3));
  }
  for(int n=0;n<16;n++) {
    std::string marks;
    for(int bit=3;bit>=0;--bit) marks+=(n&(1<<bit))?'-':'.';
    check(std::string("$")+char(n<10?'0'+n:'A'+n-10),pattern(marks,7));
    if(n>=10) check(std::string("$")+char('a'+n-10),pattern(marks,7));
  }
  for(int n=0;n<=9;n++) check(std::string("#")+char('0'+n),pattern(n==0?"-":std::string(n,'.'),3));
  for(int n=1;n<=8;n++) {
    check(std::string("%")+char('A'+n-1),pattern(std::string(n,'.'),4));
    check(std::string("%")+char('a'+n-1),pattern(std::string(n,'.'),4));
    check(std::string("%")+char('0'+n),pattern(std::string(n,'.'),7));
  }
  // Every possible non-NUL byte in all modes must be classified once, not crash,
  // and unsupported bytes must produce the agreed diagnostic and silence.
  for(char mode:std::string("_$#%")) {
    for(int n=1;n<=255;n++) {
      char c=char(n);
      bool modifier=std::string("_$#%").find(c)!=std::string::npos;
      uint8_t upper=n>='a'&&n<='z'?n-'a'+'A':n;
      bool valid=modifier||c==' ';
      if(mode=='_') valid|=alphabet.find(char(upper))!=std::string::npos;
      if(mode=='$') valid|=(upper>='A'&&upper<='F')||(c>='0'&&c<='9');
      if(mode=='#') valid|=c>='0'&&c<='9';
      if(mode=='%') valid|=(upper>='A'&&upper<='H')||(c>='1'&&c<='8');
      auto r=encode(std::string(1,mode)+c);
      assert(r.chars==std::vector<uint8_t>({uint8_t(mode),uint8_t(c)}));
      assert(r.invalid.size()==unsigned(!valid));
      if(!valid) {
        assert(r.invalid[0]==n);
        assert(r.phases==std::vector<int>{mode=='$'?-9:mode=='%'?-3:-5});
      }
    }
  }
  check("EE",{1,-3,1,-3}); check("E E",{1,-7,1,-3});
  check("E  E",{1,-14,1,-3}); check(" E ",{-7,1,-7});
  check("E$_ E",{1,-7,1,-3}); check("E$ _E",{1,-9,1,-3});
  check("$0_ E",{1,-1,1,-1,1,-1,1,-14,1,-3});
  check("E#_ E",{1,-7,1,-3});
  check("E% _E",{1,-15,1,-3});
  check("",{}); check("_$#%_",{});
  check(std::string(240,'_'),{});
  check(std::string(240,' '),{-1680});
  assert(encode(std::string(240,'E')).phases.size()==480);
  assert(encode("#"+std::string(239,'9')).phases.size()==239*18);
  auto nul=encode(std::string("E\0T",3)); assert(nul.chars==std::vector<uint8_t>{'E'}&&nul.phases==std::vector<int>({1,-3}));
  // Explicit-length view does not require a terminator, even for a full bank.
  std::vector<uint8_t> full(240,'E'); Encoder e; e.begin(full.data(),240); auto fullSeq=collect(e);
  assert(fullSeq.chars.size()==240&&fullSeq.phases.size()==480&&e.offset()==240);
  assert(e.next().kind==K::END_OF_MESSAGE);
  e.begin(nullptr,240); assert(e.next().kind==K::END_OF_MESSAGE);
  std::string hex="$F"; e.begin(reinterpret_cast<const uint8_t*>(hex.data()),hex.size()); assert(collect(e).phases==pattern("----",7));
  // Reset during a partial character discards mode, pending marks, and gap.
  e.begin(reinterpret_cast<const uint8_t*>(hex.data()),hex.size());
  assert(e.next().kind==K::MODE_SWITCH); assert(e.next().kind==K::DATA_CHARACTER); assert(e.next().kind==K::MARK);
  const uint8_t letter='E'; e.begin(&letter,1); assert(collect(e).phases==pattern(".",3));
  assert(sizeof(Encoder)<=24);
  std::cout<<"67 Morse, 22 hex, 10 unary, 24 chess characters; 1020 mode/byte classifications; exact spaces, bounded length, reset, NUL and cursor checks passed; host sizeof(Encoder)="<<sizeof(Encoder)<<"\n";
}
