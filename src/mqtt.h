/**
 * DripDrop - MQTT Manager
 *
 * Publishes relay states, system status, and sensor readings to an MQTT broker.
 * Subscribes to command topics for remote relay and timer control.
 * Uses LWT for availability tracking (online/offline).
 *
 * Disabled by default at runtime.
 * Enable via the GUI (POST /system/mqtt).
 */

#ifndef DRIPDROP_MQTT_H
#define DRIPDROP_MQTT_H

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <atomic>
#include "config.h"

// Log severity level constants
namespace LogLevel
{
  constexpr const char *DEBUG   = "debug";
  constexpr const char *INFO    = "info";
  constexpr const char *WARNING = "warning";
  constexpr const char *ERR     = "err";
}

// Event name constants for MQTT logging
namespace LogEvent
{
  constexpr const char *MODULE_SAVE = "module.save";
  constexpr const char *MODULE_REMOVED = "module.removed";
  constexpr const char *MODULE_REGISTRATION = "module.registration";
  constexpr const char *RELAY_ON = "relay.on";
  constexpr const char *RELAY_OFF = "relay.off";
  constexpr const char *RELAYS_ALL_OFF = "relays.all_off";
  constexpr const char *TIMER_START = "timer.start";
  constexpr const char *TIMER_ABORT = "timer.abort";
  constexpr const char *TIMER_EXPIRE = "timer.expire";
  constexpr const char *SCENARIO_ADD = "scenario.add";
  constexpr const char *SCENARIO_UPDATE = "scenario.update";
  constexpr const char *SCENARIO_DELETE = "scenario.delete";
  constexpr const char *SCENARIO_FIRE = "scenario.fire";
  constexpr const char *SYSTEM_NTP_SYNCED = "system.ntp_synced";
  constexpr const char *SYSTEM_BOOT = "system.boot";
  constexpr const char *SYSTEM_REBOOT = "system.reboot";
  constexpr const char *SYSTEM_WIFI_FAILED = "system.wifi_failed";
}

class MqttManager {
public:
  void begin();
  void loop(unsigned long now);

  void publishRelayState(uint8_t relayId);
  void publishAllRelayStates();
  void publishSystemStatus();
  void publishSensorReading(const char* uid, float value, const char* type, const char* unit);
  void publishAllSensorReadings();
  void publishRelayEvent(const char* event, uint8_t relayId, uint32_t seconds = 0);
  // Details too large for the MQTT buffer are replaced by detailsTruncated.
  void publishEvent(const char* level, const char* event, JsonVariantConst details = {});
  bool isConnected() const;

  /**
   * Apply changed settings (server, credentials, device name): drop the
   * current connection, rebuild topics and reconnect on the next loop().
   */
  void reconfigure();

private:
  WiFiClient _wifiClient;
  mutable PubSubClient _mqttClient;

  void reconnect(unsigned long now);
  void onMessage(char* topic, byte* payload, unsigned int length);
  void subscribe();
  void publishAvailability();
  void buildTopicPrefix();
  void disconnect();
  void connectWorker();
  void publishJson(const char* topic, const JsonDocument& doc, bool retained);
  void backOff(unsigned long now);

  unsigned long _lastReconnectAttempt = 0;
  unsigned long _reconnectDelay = 0;     // backoff; 0 = try right away
  unsigned long _lastStatePublish = 0;

  // Only the worker touches the client from enqueue until connect completes.
  // Reconfiguration waits for ownership to return to the loop.
  enum class Connection { Idle, Pending, Success, Failed };
  std::atomic<Connection> _connection{Connection::Idle};
  bool _reconfigure = false;
  String _server, _user, _password, _clientId, _topicPrefix;
  uint16_t _port = MQTT_PORT;
};

extern MqttManager Mqtt;

#endif
