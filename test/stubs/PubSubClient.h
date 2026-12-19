#pragma once
#include "WiFi.h"

struct BrokerStub {
  bool connected = false;
  bool accept = true;
  unsigned subscriptions = 0;
  std::string topic, payload;
  void (*callback)(char*, uint8_t*, unsigned) = nullptr;
};
inline BrokerStub& broker() {
  static BrokerStub state;
  return state;
}

class PubSubClient {
public:
  bool connected() { return broker().connected; }
  bool connect(const char*, const char*, const char*, const char*, uint8_t, bool, const char*) {
    return broker().connected = broker().accept;
  }
  bool publish(const char* topic, const uint8_t* data, size_t n, bool) {
    broker().topic = topic;
    broker().payload.assign(reinterpret_cast<const char*>(data), n);
    return true;
  }
  bool publish(const char* topic, const char* data, bool retain = false) {
    return publish(topic, reinterpret_cast<const uint8_t*>(data), strlen(data), retain);
  }
  bool subscribe(const char*) { ++broker().subscriptions; return true; }
  void setClient(WiFiClient&) {}
  void setServer(IPAddress, uint16_t) {}
  void setCallback(void(*fn)(char*, uint8_t*, unsigned)) { broker().callback = fn; }
  void setSocketTimeout(uint16_t) {}
  bool setBufferSize(uint16_t) { return true; }
  void loop() {}
  void disconnect() { broker().connected = false; }
};
