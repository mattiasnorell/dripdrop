#pragma once
#include "Arduino.h"

constexpr int UPDATE_SIZE_UNKNOWN = -1, U_SPIFFS = 1, U_FLASH = 0;
struct UpdateStub {
  bool running = false;
  int attempts = 0;
  bool begin(int, int) { ++attempts; running = true; return true; }
  bool isRunning() { return running; }
  void abort() { running = false; }
  bool end(bool) { running = false; return true; }
  size_t write(uint8_t*, size_t n) { return n; }
};
extern UpdateStub Update;
