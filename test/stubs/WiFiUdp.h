#pragma once
#include "WiFi.h"

struct DatagramStub {
  unsigned polls = 0;
  std::string incoming, outgoing;
};
inline DatagramStub& datagrams() {
  static DatagramStub state;
  return state;
}
class WiFiUDP {
public:
  int begin(uint16_t) { return 1; }
  void stop() {}
  int parsePacket() { ++datagrams().polls; return datagrams().incoming.size(); }
  int read(char* buf, size_t length) {
    size_t n = datagrams().incoming.copy(buf, length);
    datagrams().incoming.erase(0, n);
    return n;
  }
  void flush() { datagrams().incoming.clear(); }
  IPAddress remoteIP() { return IPAddress(); }
  uint16_t remotePort() { return 4210; }
  bool beginPacket(IPAddress, uint16_t) { return true; }
  void write(const uint8_t* data, size_t n) {
    datagrams().outgoing.assign(reinterpret_cast<const char*>(data), n);
  }
  void endPacket() {}
};
