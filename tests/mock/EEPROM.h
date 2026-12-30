#pragma once
#include <cstdint>
#include <array>
#include <vector>
#include <cassert>
extern void (*eepromUpdateHook)();
struct EEPROMMock {
  std::array<uint8_t,1024> data;
  std::vector<int> reads, updates, writes;
  uint8_t read(int addr) {
    assert(addr >= 0 && addr < (int)data.size());
    reads.push_back(addr);
    return data[addr];
  }
  void update(int addr, uint8_t b) {
    if (eepromUpdateHook) eepromUpdateHook();
    assert(addr >= 0 && addr < (int)data.size());
    updates.push_back(addr);
    if (data[addr] != b) {
      writes.push_back(addr);
      data[addr] = b;
    }
  }
  void clearLog() { reads.clear(); updates.clear(); writes.clear(); }
};
extern EEPROMMock EEPROM;
