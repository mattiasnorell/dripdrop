// Settings reads share an explicit allowlist. Never serialize Settings.encode()
// here because it includes credentials used for persistence.
#include "api_utils.h"
#include "mqtt.h"
#include "timers.h"
#include <WiFi.h>

static void deviceName(JsonObject out) {
  out["name"] = Settings.name;
}

static void relaySettings(JsonObject out) {
  out["manualMaxOnSeconds"] = Timers.getManualMaxOnSec();
}

static void mqttSettings(JsonObject out) {
  out["enabled"] = Settings.mqttEnabled;
  out["server"] = Settings.mqttServer;
  out["port"] = Settings.mqttPort;
  out["user"] = Settings.mqttUser;
  out["connected"] = Mqtt.isConnected();
}

static void wifiSettings(JsonObject out) {
  if (Runtime.apMode) out["ssid"] = nullptr;
  else out["ssid"] = WiFi.SSID();
  out["connected"] = !Runtime.apMode && WiFi.status() == WL_CONNECTED;
  out["apMode"] = Runtime.apMode;
}

static void sendSection(void (*fill)(JsonObject)) {
  JsonDocument doc;
  fill(doc.to<JsonObject>());
  sendJson(doc);
}

void handleSystemNameGet() { sendSection(deviceName); }
void handleRelaySettingsGet() { sendSection(relaySettings); }
void handleSystemMqttGet() { sendSection(mqttSettings); }
void handleSystemWifiGet() { sendSection(wifiSettings); }

void handleSystemSettings() {
  JsonDocument doc;
  deviceName(doc["device"].to<JsonObject>());
  relaySettings(doc["relays"].to<JsonObject>());
  wifiSettings(doc["wifi"].to<JsonObject>());
  mqttSettings(doc["mqtt"].to<JsonObject>());
  sendJson(doc);
}
