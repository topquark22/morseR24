#include "Arduino.h"
int adcRaw=1023, adcReads=0;
std::vector<std::tuple<char,int,int>> gpioEvents;
uint32_t mockMillis=0;
std::vector<int> gpioReads;
std::vector<std::tuple<bool,bool,uint32_t>> phases;
std::vector<bool> delayFollowerLevels;
void (*serialAvailableHook)() = nullptr;
void (*eepromUpdateHook)() = nullptr;
void (*radioWriteHook)() = nullptr;
void (*radioAvailableHook)() = nullptr;

#include "RF24.h"
RF24* mockRadio = nullptr;
