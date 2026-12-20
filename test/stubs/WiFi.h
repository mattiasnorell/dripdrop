/**
 * WiFi.h stub for native unit testing.
 */
#ifndef WIFI_H_STUB
#define WIFI_H_STUB

#include "Arduino.h"
constexpr int WL_CONNECTED = 3;

class IPAddress {
public:
  IPAddress() {}
  IPAddress(uint32_t addr) : _addr(addr) {}
  operator uint32_t() const { return _addr; }
  String toString() const { return "192.168.1.10"; }
  uint8_t& operator[](size_t index) { return reinterpret_cast<uint8_t*>(&_addr)[index]; }
  bool fromString(const char*) { return false; }
private:
  uint32_t _addr = 0;
};

class WiFiClient {
public:
  void setTimeout(uint32_t) {}
  bool connect(const char*, uint16_t) { return false; }
  bool connected() { return false; }
  void stop() {}
  int available() { return 0; }
  int read() { return -1; }
  size_t write(uint8_t) { return 0; }
  size_t write(const uint8_t*, size_t) { return 0; }
};

class WiFiClass {
public:
  IPAddress localIP() const { return IPAddress(); }
  IPAddress subnetMask() const { return IPAddress(); }
  String macAddress() const { return "00:11:22:33:44:55"; }
  bool hostByName(const char*, IPAddress&) { return true; }
  int status() const { return WL_CONNECTED; }
  String SSID() const { return "garden"; }
  int RSSI() const { return -45; }
  const char* macAddress(char* buf) const { if (buf) buf[0] = '\0'; return buf; }
};

extern WiFiClass WiFi;

#endif // WIFI_H_STUB
