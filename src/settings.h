#pragma once

#include "config.h"
#include <ArduinoJson.h>
#include <atomic>

struct DeviceSettings {
  String name = "dripdrop";
  String wifiSsid, wifiPassword;
  String mqttServer = MQTT_SERVER;
  String mqttUser = MQTT_USER;
  String mqttPassword = MQTT_PASSWORD;
  uint16_t mqttPort = MQTT_PORT;
  bool mqttEnabled = false;
  uint32_t manualMaxOnSec = DEFAULT_MANUAL_MAX_ON_SEC;

  bool decode(JsonObjectConst obj);
  void encode(JsonDocument& doc) const;
  void load();
  enum class Result { Invalid, Unchanged, Failed, Saved };
  Result commit(const JsonDocument& doc);
};

struct DeviceRuntime {
  bool apMode = false;
  String hostname = MDNS_HOSTNAME;
  std::atomic<bool> ntpSynced{false};
  bool configReady = false;
#if DRIPDROP_DIAGNOSTICS
  uint32_t maxLoopMs = 0;
  uint32_t maxAcceptToApiMs = 0;
  uint32_t maxApiHandlerMs = 0;
  uint32_t maxJsonUs = 0;
  uint32_t maxJsonSendMs = 0;
#endif
};

extern DeviceSettings Settings;
extern DeviceRuntime Runtime;
