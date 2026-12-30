#pragma once
#include <cstdint>
#include <cstdlib>
#include <cctype>
#include <algorithm>
#include <array>
#include <string>
#include <sstream>
#include <vector>
#include <deque>
#include <tuple>
using byte = uint8_t;
using __FlashStringHelper = char;
using std::min;
#define PROGMEM
#define F(x) x
#define HIGH 1
#define LOW 0
#define OUTPUT 1
#define INPUT 0
#define INPUT_PULLUP 2
#define A0 14
#define A1 15
#define A2 16
#define A3 17
#define A4 18
#define A5 19
#define A7 21
#ifndef NUM_ANALOG_INPUTS
#define NUM_ANALOG_INPUTS 8
#endif
#define HEX 16
#define DEC 10
extern void (*serialAvailableHook)();
struct SerialMock {
  std::deque<byte> rx;
  std::string output;
  int txSpace = 64;
  void begin(int) {}
  void print(uint8_t v) { print(unsigned(v)); }
  template<class T> void print(T v) { std::ostringstream s; s<<v; output+=s.str(); }
  template<class T> void print(T v,int base) { if(base==16) { std::ostringstream s; s<<std::uppercase<<std::hex<<(uint64_t)v; output+=s.str(); } else print(v); }
  template<class T> void println(T v) { print(v); output+="\n"; }
  template<class T> void println(T v,int base) { print(v,base); output+="\n"; }
  void println() { output+="\n"; }
  int availableForWrite() { return txSpace; }
  int available() { if (serialAvailableHook) serialAvailableHook(); return rx.size(); }
  int peek() { return rx.empty() ? -1 : rx.front(); }
  int read() { int b=rx.front(); rx.pop_front(); return b; }
};
extern SerialMock Serial;
extern std::array<int,22> pinInputs, pinWrites;
extern std::vector<uint32_t> delays;
extern std::vector<bool> delayFollowerLevels;
extern std::vector<int> gpioReads;
extern std::vector<std::tuple<bool,bool,uint32_t>> phases;
extern int adcRaw, adcReads;
extern std::vector<std::tuple<char,int,int>> gpioEvents;
extern uint32_t mockMillis;
inline unsigned long millis() { return mockMillis; }
inline int digitalRead(int p) { gpioReads.push_back(p); return pinInputs.at(p); }
inline void digitalWrite(int p, int v) { pinWrites.at(p)=v; gpioEvents.emplace_back('D',p,v); }
inline int analogRead(int p) { ++adcReads; gpioEvents.emplace_back('R',p,adcRaw); return adcRaw; }
inline void analogWrite(int p, int v) { pinWrites.at(p)=v; gpioEvents.emplace_back('A',p,v); }
inline void pinMode(int p, int v) { gpioEvents.emplace_back('M',p,v); }
inline void delay(uint32_t ms) { delays.push_back(ms); delayFollowerLevels.push_back(pinWrites[7] == HIGH); phases.emplace_back(pinWrites[3] == LOW, pinWrites[2] == HIGH, ms); }
inline char toUpperCase(char c) { return std::toupper((unsigned char)c); }
inline char toLowerCase(char c) { return std::tolower((unsigned char)c); }
