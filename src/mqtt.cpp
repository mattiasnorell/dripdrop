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

extern String deviceName;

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
  if (!_enabled) {
    DEBUG_PRINTLN(F("[MQTT] Disabled"));
    return;
  }

  if (_server.length() == 0) {
    _server = MQTT_SERVER;
    _port = MQTT_PORT;
    _user = MQTT_USER;
    _password = MQTT_PASSWORD;
  }

  if (_server.length() == 0) {
    DEBUG_PRINTLN(F("[MQTT] No server configured"));
    return;
  }

  _mqttClient.setClient(_wifiClient);
  _mqttClient.setBufferSize(MQTT_BUFFER_SIZE);
  _mqttClient.setSocketTimeout(2);
  _mqttClient.setCallback([](char* topic, byte* payload, unsigned int length) {
    Mqtt.onMessage(topic, payload, length);
  });

  buildTopicPrefix();

  DEBUG_PRINTF("[MQTT] Configured: %s:%d\n", _server.c_str(), _port);
}

void MqttManager::loop(unsigned long now) {
  if (!_enabled) return;
  if (_server.length() == 0) return;
  if (WiFi.status() != WL_CONNECTED) return;

  if (!_mqttClient.connected()) {
    reconnect(now);
  }

  if (_mqttClient.connected()) {
    _mqttClient.loop();

    if (now - _lastStatePublish >= MQTT_STATE_INTERVAL_MS) {
      _lastStatePublish = now;
      publishAllRelayStates();
      publishSystemStatus();
      publishAllSensorReadings();
    }
  }
}

// Resolve the broker without blocking: an IP literal is used as is; a
// hostname is looked up on the network worker and cached. Returns false while
// no address is known yet.
bool MqttManager::brokerAddress(IPAddress& out) {
  if (out.fromString(_server.c_str())) return true;

  uint32_t ip = _resolvedIp.load();
  if (ip != 0) {
    out = ip;
    return true;
  }

  if (!_resolving.exchange(true)) {
    String host = _server;
    uint32_t generation = _dnsGeneration.load();
    bool queued = netWorkerPost([this, host, generation]() {
      IPAddress result;
      bool ok = WiFi.hostByName(host.c_str(), result);
      if (generation == _dnsGeneration.load()) {
        if (ok) _resolvedIp.store((uint32_t)result);
        else _dnsFailed.store(true);
      }
      _resolving.store(false);
    });
    if (!queued) _resolving.store(false);
  }
  return false;
}

void MqttManager::reconnect(unsigned long now) {
  if (now - _lastReconnectAttempt < _reconnectDelay) return;

  // A failed lookup counts as a failed attempt, so an unresolvable host is
  // retried with backoff (checked before brokerAddress() starts a new one).
  if (_dnsFailed.exchange(false)) {
    DEBUG_PRINTF("[MQTT] Cannot resolve %s\n", _server.c_str());
    backOff(now);
    return;
  }

  IPAddress brokerIp;
  if (!brokerAddress(brokerIp)) return;  // lookup in progress; check next loop()

  _lastReconnectAttempt = now;
  _mqttClient.setServer(brokerIp, _port);
  // Bounds the TCP connect (and later socket I/O) so a dead broker can only
  // stall loop() briefly. WiFiClient's default connect timeout is 3 s.
  _wifiClient.setTimeout(MQTT_CONNECT_TIMEOUT_SEC);

  String clientId = "dripdrop-" + deviceName;
  String willTopic = _topicPrefix + "/status";

  DEBUG_PRINTF("[MQTT] Connecting to %s:%d...\n", _server.c_str(), _port);

  bool connected = _mqttClient.connect(
    clientId.c_str(),
    _user.length() ? _user.c_str() : nullptr,
    _password.length() ? _password.c_str() : nullptr,
    willTopic.c_str(),
    1,      // QoS 1
    true,   // retain
    "offline"
  );

  if (connected) {
    DEBUG_PRINTLN(F("[MQTT] Connected"));
    _reconnectDelay = MQTT_RECONNECT_INTERVAL_MS;
    publishAvailability();
    subscribe();
    publishAllRelayStates();
    publishSystemStatus();
    _lastStatePublish = now;
  } else {
    DEBUG_PRINTF("[MQTT] Connect failed, rc=%d\n", _mqttClient.state());
    _resolvedIp.store(0);  // look the broker up again in case it moved
    backOff(now);
  }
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
      Timers.abort(relayId);
      Relays.setState(index, false, RelaySource::NONE);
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
  if (!_mqttClient.connected()) return;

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
  time_t now = time(nullptr);
  if (Timers.isActive(relayId, now) && n < (int)sizeof(payload)) {
    n += snprintf(payload + n, sizeof(payload) - n,
                  ",\"timerRemaining\":%lu",
                  (unsigned long)Timers.getRemainingSeconds(relayId, now));
  }
  if (n < (int)sizeof(payload)) {
    snprintf(payload + n, sizeof(payload) - n, "}");
  }

  char topic[64];
  snprintf(topic, sizeof(topic), "%s/relay/%d/state", _topicPrefix.c_str(), relayId);
  _mqttClient.publish(topic, payload, true);
}

void MqttManager::publishAllRelayStates() {
  for (uint8_t i = 1; i <= NUM_RELAYS; i++) {
    publishRelayState(i);
  }
}

void MqttManager::publishSystemStatus() {
  if (!_mqttClient.connected()) return;

  char payload[160];
  snprintf(payload, sizeof(payload),
           "{\"uptime\":%lu,\"freeHeap\":%lu,\"wifi\":%d,\"ntp\":%s,\"relays\":%u}",
           (unsigned long)millis(),
           (unsigned long)ESP.getFreeHeap(),
           (int)WiFi.RSSI(),
           (time(nullptr) > MIN_VALID_UNIX_TIME) ? "true" : "false",
           (unsigned)Relays.getActiveCount());

  char topic[64];
  snprintf(topic, sizeof(topic), "%s/system/state", _topicPrefix.c_str());
  _mqttClient.publish(topic, payload, true);
}

void MqttManager::publishSensorReading(const char* uid, float value,
                                       const char* type, const char* unit) {
  if (!_mqttClient.connected()) return;

  char payload[128];
  snprintf(payload, sizeof(payload),
           "{\"device\":\"%s\",\"value\":%.2f,\"type\":\"%s\",\"unit\":\"%s\"}",
           deviceName.c_str(), value, type ? type : "", unit ? unit : "");

  char topic[96];
  snprintf(topic, sizeof(topic), "%s/sensor/%s", _topicPrefix.c_str(), uid);
  _mqttClient.publish(topic, payload, true);
}

void MqttManager::publishAllSensorReadings() {
  if (!_mqttClient.connected()) return;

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
  return _mqttClient.connected();
}

void MqttManager::setServer(const char* server, uint16_t port) {
  if (_server != server) {
    _dnsGeneration++;     // a lookup still in flight is for the old server
    _resolvedIp.store(0);
  }
  _server = server;
  _port = port;
}

void MqttManager::setCredentials(const char* user, const char* password) {
  _user = user;
  _password = password;
}

void MqttManager::setEnabled(bool enabled) {
  _enabled = enabled;
  if (!enabled) disconnect();
}

void MqttManager::reconfigure() {
  disconnect();
  _reconnectDelay = 0;  // connect again right away
  if (_enabled) begin();
}

void MqttManager::disconnect() {
  if (_mqttClient.connected()) {
    String topic = _topicPrefix + "/status";
    _mqttClient.publish(topic.c_str(), "offline", true);
    _mqttClient.disconnect();
  }
}

void MqttManager::publishEvent(const char* level, const char* event, const char* details) {
  if (!_mqttClient.connected()) return;

  // `details` is already a JSON object string built by the caller, so splice it
  // in directly instead of parsing and re-serializing it through ArduinoJson.
  char payload[MQTT_BUFFER_SIZE];
  int n = snprintf(payload, sizeof(payload),
                   "{\"app\":\"dripdrop\",\"module\":\"%s\",\"level\":\"%s\",\"event\":\"%s\"",
                   deviceName.c_str(), level, event);
  if (details && details[0] != '\0' && n < (int)sizeof(payload)) {
    n += snprintf(payload + n, sizeof(payload) - n, ",\"details\":%s", details);
  }
  if (n < (int)sizeof(payload)) {
    snprintf(payload + n, sizeof(payload) - n, "}");
  }

  char topic[64];
  snprintf(topic, sizeof(topic), "%s/event", _topicPrefix.c_str());
  _mqttClient.publish(topic, payload);
}

void MqttManager::publishEventJson(const char* level, const char* event, JsonVariantConst details) {
  if (!_mqttClient.connected()) return;

  char topic[64];
  snprintf(topic, sizeof(topic), "%s/event", _topicPrefix.c_str());

  JsonDocument doc;
  doc["app"]    = "dripdrop";
  doc["module"] = deviceName;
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

  char payload[MQTT_BUFFER_SIZE];
  size_t n = serializeJson(doc, payload, sizeof(payload));
  _mqttClient.publish(topic, reinterpret_cast<const uint8_t*>(payload), n, false);
}

void MqttManager::buildTopicPrefix() {
  _topicPrefix = "dripdrop/" + deviceName;
}
