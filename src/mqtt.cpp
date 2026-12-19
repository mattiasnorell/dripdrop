/**
 * DripDrop - MQTT Manager Implementation
 */

#include "mqtt.h"
#include <ArduinoJson.h>
#include "relays.h"
#include "timers.h"
#include "types.h"
#include "modules.h"
#include "net_worker.h"

#include "settings.h"

MqttManager Mqtt;

// Helper: convert RelaySource enum to string
static const char* sourceToString(RelaySource src) {
  switch (src) {
    case RelaySource::MANUAL:   return "MANUAL";
    case RelaySource::TIMER:    return "TIMER";
    case RelaySource::SCENARIO: return "SCENARIO";
    default:                    return "NONE";
  }
}

void MqttManager::begin() {
  _mqttClient.setClient(_wifiClient);
  _mqttClient.setSocketTimeout(MQTT_CONNECT_TIMEOUT_SEC);
  _mqttClient.setCallback([](char* topic, byte* payload, unsigned int length) {
    Mqtt.onMessage(topic, payload, length);
  });
  buildTopicPrefix();
}

void MqttManager::loop(unsigned long now) {
  Connection state = _connection.load();
  if (state == Connection::Pending) return;
  if (state != Connection::Idle) _connection.store(Connection::Idle);
  if (_reconfigure) {
    reconfigure();
    return;
  }
  if (state == Connection::Failed) backOff(now);
  if (state == Connection::Success && WiFi.status() != WL_CONNECTED) {
    _wifiClient.stop();
    return;
  }
  if (!Settings.mqttEnabled || !Settings.mqttServer.length() || WiFi.status() != WL_CONNECTED) return;
  if (state == Connection::Success) {
    _reconnectDelay = MQTT_RECONNECT_INTERVAL_MS;
    publishAvailability();
    subscribe();
    publishAllRelayStates();
    publishSystemStatus();
    _lastStatePublish = now;
  }
  if (!isConnected()) {
    reconnect(now);
    return;
  }
  _mqttClient.loop();
  if (now - _lastStatePublish >= MQTT_STATE_INTERVAL_MS) {
    _lastStatePublish = now;
    publishAllRelayStates();
    publishSystemStatus();
    publishAllSensorReadings();
  }
}

void MqttManager::reconnect(unsigned long now) {
  if (now - _lastReconnectAttempt < _reconnectDelay) return;
  _lastReconnectAttempt = now;
  _server = Settings.mqttServer;
  _user = Settings.mqttUser;
  _password = Settings.mqttPassword;
  _port = Settings.mqttPort;
  _clientId = "dripdrop-" + Settings.name;
  if (_server != Settings.mqttServer || _user != Settings.mqttUser ||
      _password != Settings.mqttPassword || _clientId.length() != 9 + Settings.name.length() ||
      _topicPrefix.length() != 9 + Settings.name.length()) {
    buildTopicPrefix();
    backOff(now);
    return;
  }
  _connection.store(Connection::Pending);
  if (!netWorkerPost([]() { Mqtt.connectWorker(); })) {
    _connection.store(Connection::Idle);
    backOff(now);
  }
}

void MqttManager::connectWorker() {
  IPAddress ip;
  String will = _topicPrefix + "/status";
  bool ok = will.length() == _topicPrefix.length() + 7 &&
            (ip.fromString(_server.c_str()) || WiFi.hostByName(_server.c_str(), ip)) &&
            _mqttClient.setBufferSize(MQTT_BUFFER_SIZE);
  if (ok) {
    _mqttClient.setServer(ip, _port);
    _wifiClient.setTimeout(MQTT_CONNECT_TIMEOUT_SEC);
    ok = _mqttClient.connect(_clientId.c_str(), _user.length() ? _user.c_str() : nullptr,
                             _password.length() ? _password.c_str() : nullptr,
                             will.c_str(), 1, true, "offline");
  }
  _connection.store(ok ? Connection::Success : Connection::Failed);
}

// Schedule the next attempt: 15 s, 30 s, 60 s, ... up to the max.
void MqttManager::backOff(unsigned long now) {
  _lastReconnectAttempt = now;
  _reconnectDelay = _reconnectDelay == 0 ? MQTT_RECONNECT_INTERVAL_MS
                                         : min(_reconnectDelay * 2, MQTT_RECONNECT_MAX_INTERVAL_MS);
}

void MqttManager::subscribe() {
  String relayTopic = _topicPrefix + "/relay/+/set";
  String timerTopic = _topicPrefix + "/timer/+/set";

  _mqttClient.subscribe(relayTopic.c_str());
  _mqttClient.subscribe(timerTopic.c_str());

  DEBUG_PRINTF("[MQTT] Subscribed to %s\n", relayTopic.c_str());
  DEBUG_PRINTF("[MQTT] Subscribed to %s\n", timerTopic.c_str());
}

void MqttManager::publishAvailability() {
  String topic = _topicPrefix + "/status";
  _mqttClient.publish(topic.c_str(), "online", true);
}

// Parse "<kind><id>/set" (kind includes its trailing '/', e.g. "relay/").
static bool parseSetTopic(const char* relative, const char* kind, uint8_t& id) {
  size_t kindLen = strlen(kind);
  if (strncmp(relative, kind, kindLen) != 0) return false;
  const char* digits = relative + kindLen;
  char* end;
  long v = strtol(digits, &end, 10);
  if (end == digits || v < 0 || v > 255 || strcmp(end, "/set") != 0) return false;
  id = (uint8_t)v;
  return true;
}

void MqttManager::onMessage(char* topic, byte* payload, unsigned int length) {
  // Commands are short ("ON", "OFF", "ABORT", {"duration":N}); ignore anything
  // that doesn't fit rather than sizing a stack array from the network.
  char msg[64];
  if (length >= sizeof(msg)) return;
  memcpy(msg, payload, length);
  msg[length] = '\0';

  const size_t prefixLen = _topicPrefix.length();
  if (strncmp(topic, _topicPrefix.c_str(), prefixLen) != 0 || topic[prefixLen] != '/') return;
  const char* relative = topic + prefixLen + 1;
  uint8_t relayId;

  // Parse: relay/{id}/set
  if (parseSetTopic(relative, "relay/", relayId)) {
    int8_t index = Relays.findByRelayId(relayId);
    if (index < 0) return;

    // State changes are published by the Relays change hook. Note that
    // publishing reuses PubSubClient's buffer, so `topic` is invalid after.
    if (strcasecmp(msg, "ON") == 0) {
      Timers.manualOn(relayId);  // starts the failsafe auto-off if configured
    } else if (strcasecmp(msg, "OFF") == 0) {
      Timers.off(relayId);
    } else {
      publishRelayState(relayId);  // unknown command: echo the current state
    }
    return;
  }

  // Parse: timer/{id}/set
  if (parseSetTopic(relative, "timer/", relayId)) {
    if (!Relays.isValidId(relayId)) return;

    if (strcasecmp(msg, "ABORT") == 0) {
      Timers.abort(relayId);
    } else {
      JsonDocument doc;
      if (deserializeJson(doc, msg) == DeserializationError::Ok && doc["duration"].is<int>()) {
        uint32_t duration = doc["duration"];
        if (duration > 0 && duration <= MAX_TIMER_DURATION_SEC) {
          Timers.start(relayId, duration);
        }
      }
    }
    return;
  }
}

void MqttManager::publishRelayState(uint8_t relayId) {
  if (!isConnected()) return;

  int8_t index = Relays.findByRelayId(relayId);
  if (index < 0) return;

  const Relay* relay = Relays.getRelay(index);
  if (!relay) return;

  // Build the payload on the stack to avoid per-call heap allocation.
  char payload[128];
  int n = snprintf(payload, sizeof(payload),
                   "{\"isOn\":%s,\"source\":\"%s\"",
                   relay->isOn ? "true" : "false",
                   sourceToString(relay->source));
  if (relay->lastRunStart > 0 && n < (int)sizeof(payload)) {
    n += snprintf(payload + n, sizeof(payload) - n,
                  ",\"lastRunStart\":%ld", (long)relay->lastRunStart);
  }
  uint32_t now = millis();
  if (Timers.isActive(relayId, now) && n < (int)sizeof(payload)) {
    n += snprintf(payload + n, sizeof(payload) - n,
                  ",\"timerRemaining\":%lu",
                  (unsigned long)Timers.getRemainingSeconds(relayId, now));
  }
  if (n < (int)sizeof(payload)) {
    snprintf(payload + n, sizeof(payload) - n, "}");
  }

  char topic[96];
  snprintf(topic, sizeof(topic), "%s/relay/%d/state", _topicPrefix.c_str(), relayId);
  _mqttClient.publish(topic, payload, true);
}

void MqttManager::publishAllRelayStates() {
  for (uint8_t i = 1; i <= NUM_RELAYS; i++) {
    publishRelayState(i);
  }
}

void MqttManager::publishSystemStatus() {
  if (!isConnected()) return;

  char payload[160];
  snprintf(payload, sizeof(payload),
           "{\"uptime\":%lu,\"freeHeap\":%lu,\"wifi\":%d,\"ntp\":%s,\"relays\":%u}",
           (unsigned long)millis(),
           (unsigned long)ESP.getFreeHeap(),
           (int)WiFi.RSSI(),
           Runtime.ntpSynced.load() ? "true" : "false",
           (unsigned)Relays.getActiveCount());

  char topic[96];
  snprintf(topic, sizeof(topic), "%s/system/state", _topicPrefix.c_str());
  _mqttClient.publish(topic, payload, true);
}

void MqttManager::publishSensorReading(const char* uid, float value,
                                       const char* type, const char* unit) {
  if (!isConnected()) return;

  JsonDocument doc;
  doc["device"] = Settings.name;
  doc["value"] = value;
  doc["type"] = type ? type : "";
  doc["unit"] = unit ? unit : "";
  char topic[96];
  int n = snprintf(topic, sizeof(topic), "%s/sensor/%s", _topicPrefix.c_str(), uid);
  if (n > 0 && n < (int)sizeof(topic)) publishJson(topic, doc, true);
}

void MqttManager::publishAllSensorReadings() {
  if (!isConnected()) return;

  uint8_t count = Modules.registeredCount();
  for (uint8_t i = 0; i < count; i++) {
    ModuleInfo info;
    if (!Modules.getRegistered(i, info)) continue;
    if (info.role != ROLE_SENSOR) continue;
    if (!info.publish) continue;  // module opted out of MQTT publishing

    SensorResponse resp;
    if (!Modules.readModule(info.addr, resp)) continue;  // skip on I²C/sensor error

    publishSensorReading(info.uid, resp.value, info.type, info.unit);
  }
}

bool MqttManager::isConnected() const {
  return _connection.load() == Connection::Idle && _mqttClient.connected();
}

void MqttManager::reconfigure() {
  if (_connection.load() != Connection::Idle) {
    _reconfigure = true;
    return;
  }
  _reconfigure = false;
  disconnect();
  _reconnectDelay = 0;
  buildTopicPrefix();
}

void MqttManager::disconnect() {
  if (isConnected()) {
    String topic = _topicPrefix + "/status";
    _mqttClient.publish(topic.c_str(), "offline", true);
    _mqttClient.disconnect();
  }
}

void MqttManager::publishRelayEvent(const char* event, uint8_t relayId, uint32_t seconds) {
  if (!isConnected()) return;
  JsonDocument details;
  details["relayId"] = relayId;
  if (seconds) details["duration"] = seconds;
  if (!details.overflowed()) publishEvent(LogLevel::INFO, event, details.as<JsonVariantConst>());
}

void MqttManager::publishJson(const char* topic, const JsonDocument& doc, bool retained) {
  if (doc.overflowed() || measureJson(doc) + strlen(topic) + 7 > MQTT_BUFFER_SIZE) return;
  char payload[MQTT_BUFFER_SIZE];
  size_t n = serializeJson(doc, payload, sizeof(payload));
  _mqttClient.publish(topic, reinterpret_cast<const uint8_t*>(payload), n, retained);
}

void MqttManager::publishEvent(const char* level, const char* event, JsonVariantConst details) {
  if (!isConnected()) return;

  char topic[96];
  snprintf(topic, sizeof(topic), "%s/event", _topicPrefix.c_str());

  JsonDocument doc;
  doc["app"]    = "dripdrop";
  doc["module"] = Settings.name;
  doc["level"]  = level;
  doc["event"]  = event;
  if (!details.isNull()) doc["details"] = details;

  // PubSubClient's buffer also holds the fixed header (up to 5 bytes), the
  // 2-byte topic length and the topic; publish() fails if the total exceeds it.
  const size_t maxPayload = MQTT_BUFFER_SIZE - 7 - strlen(topic);
  if (measureJson(doc) > maxPayload) {
    doc.remove("details");
    doc["detailsTruncated"] = true;
  }

  publishJson(topic, doc, false);
}

void MqttManager::buildTopicPrefix() {
  _topicPrefix = "dripdrop/" + Settings.name;
}
