/**
 * DripDrop - Device Discovery implementation
 */

#include "DeviceDiscovery.h"

#include <WiFi.h>
#include <ArduinoJson.h>

#include "settings.h"
static constexpr size_t DISCOVERY_PAYLOAD_MAX = 256;

DeviceDiscovery Discovery;

void DeviceDiscovery::begin() {
  // If we already have a station connection, start immediately and announce.
  // Otherwise handle() will start the socket the first time STA connectivity
  // is (re)acquired.
  if (!Runtime.apMode && WiFi.status() == WL_CONNECTED) {
    startSocket();
    broadcastAnnounce();
  }
}

void DeviceDiscovery::handle(unsigned long now) {
  // STA-only. In AP mode (or once the link drops) tear the socket down so it
  // is rebuilt — and a fresh announce sent — when the station link returns.
  if (Runtime.apMode || WiFi.status() != WL_CONNECTED) {
    stopSocket();
    return;
  }

  if (uint32_t(now - _lastPoll) < DISCOVERY_POLL_MS) return;
  _lastPoll = now;
  if (!_socketStarted) {
    startSocket();
    broadcastAnnounce();
    return;
  }

  handlePacket();

  if (now - _lastHeartbeat >= DISCOVERY_HEARTBEAT_INTERVAL_MS) {
    broadcastAnnounce();
  }
}

void DeviceDiscovery::startSocket() {
  if (_socketStarted) return;
  _socketStarted = _udp.begin(DISCOVERY_PORT) != 0;
}

void DeviceDiscovery::stopSocket() {
  if (!_socketStarted) return;
  _udp.stop();
  _socketStarted = false;
}

void DeviceDiscovery::handlePacket() {
  int size = _udp.parsePacket();  // non-blocking: 0 when nothing is queued
  if (size <= 0) return;

  char buf[DISCOVERY_PAYLOAD_MAX];
  if (size >= (int)sizeof(buf)) { _udp.flush(); return; }
  int len = _udp.read(buf, sizeof(buf) - 1);
  if (len <= 0) return;
  buf[len] = '\0';

  // Capture the sender before parsing — a malformed packet still consumed it.
  IPAddress from = _udp.remoteIP();
  uint16_t fromPort = _udp.remotePort();

  JsonDocument doc;
  if (deserializeJson(doc, buf, len) != DeserializationError::Ok) return;

  if (doc["type"].is<const char*>() &&
      strcmp(doc["type"].as<const char*>(), "DISCOVER") == 0) {
    sendTo(from, fromPort);  // unicast reply straight back to the requester
  }
}

size_t DeviceDiscovery::buildPayload(char* out, size_t outLen) {
  JsonDocument doc;
  doc["type"]       = "ANNOUNCE";
  doc["mac"]        = WiFi.macAddress();
  doc["hostname"]   = Runtime.hostname + ".local";
  doc["name"]       = Settings.name;
  doc["ip"]         = WiFi.localIP().toString();
  doc["fw_version"] = FIRMWARE_VERSION;
  if (doc.overflowed() || measureJson(doc) > outLen) return 0;
  return serializeJson(doc, out, outLen);
}

void DeviceDiscovery::sendTo(IPAddress ip, uint16_t port) {
  if (!_socketStarted) return;
  char payload[640];  // includes JSON escaping and derived hostname
  size_t n = buildPayload(payload, sizeof(payload));
  if (!n || !_udp.beginPacket(ip, port)) return;
  _udp.write(reinterpret_cast<const uint8_t*>(payload), n);
  _udp.endPacket();
}

void DeviceDiscovery::broadcastAnnounce() {
  sendTo(broadcastAddress(), DISCOVERY_PORT);
  _lastHeartbeat = millis();
}

IPAddress DeviceDiscovery::broadcastAddress() const {
  // Subnet-directed broadcast (host bits all 1s), recomputed each send so a
  // DHCP lease change is picked up. Preferred over 255.255.255.255 because
  // some WiFi drivers drop global broadcasts on the TX path.
  IPAddress ip = WiFi.localIP();
  IPAddress mask = WiFi.subnetMask();
  IPAddress bcast;
  for (int i = 0; i < 4; i++) {
    bcast[i] = (ip[i] & mask[i]) | (~mask[i] & 0xFF);
  }
  return bcast;
}
