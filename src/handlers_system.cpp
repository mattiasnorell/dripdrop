/**
 * DripDrop - System & MQTT HTTP Handlers
 *
 * Handles: /, /system/status, /system/ip, /system/ping, /system/time,
 *          /system/reboot, /system/name, /system/mqtt.
 */

#include "api_utils.h"
#include "config.h"
#include "mqtt.h"
#include "wifi_manager.h"
#include <WiFi.h>
#include <time.h>

void handleSystemStatus() {
  SystemStatus status = getSystemStatus();

  JsonDocument doc;
  doc["firmware"] = FIRMWARE_VERSION;
  doc["uptime"] = status.uptime;
  char uptimeFormatted[24];
  snprintf(uptimeFormatted, sizeof(uptimeFormatted), "%lud %luh %lum",
           (unsigned long)(status.uptime / 86400000),
           (unsigned long)((status.uptime / 3600000) % 24),
           (unsigned long)((status.uptime / 60000) % 60));
  doc["uptimeFormatted"] = uptimeFormatted;
  doc["freeHeap"] = status.freeHeap;
  doc["wifiConnected"] = status.wifiConnected;
  doc["wifiRssi"] = status.wifiRssi;
  doc["apMode"] = status.apMode;
  doc["ntpSynced"] = status.ntpSynced;
  doc["currentTime"] = status.currentTime;
  doc["activeRelays"] = status.activeRelays;
  doc["activeScenarios"] = status.activeScenarios;

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleSystemIp() {
  server.send(200, "text/plain",
              apMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString());
}

void handleSystemPing() {
  sendJsonResponse(200, "pong");
}

void handleSystemTime() {
  JsonDocument doc;
  time_t now = time(nullptr);
  doc["unixTime"] = now;
  doc["synced"] = ntpSynced;

  if (ntpSynced) {
    struct tm timeInfo;
    localtime_r(&now, &timeInfo);

    char buffer[32];
    strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &timeInfo);
    doc["formatted"] = buffer;
    doc["dayOfWeek"] = timeInfo.tm_wday;
  }

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleSystemTimePost() {
  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  if (!doc["unixTime"].is<long>()) {
    sendJsonError(400, "unixTime (integer) is required");
    return;
  }

  time_t newTime = doc["unixTime"];
  if (newTime <= MIN_VALID_UNIX_TIME) {
    sendJsonError(400, "unixTime value is invalid");
    return;
  }

  struct timeval tv;
  tv.tv_sec = newTime;
  tv.tv_usec = 0;
  settimeofday(&tv, nullptr);

  ntpSynced = true;

  sendJsonResponse(200, "ok");
}

void handleSystemReboot() {
  sendJsonResponse(200, "Rebooting...");
  Mqtt.publishEvent(LogLevel::INFO, LogEvent::SYSTEM_REBOOT);
  delay(500);
  ESP.restart();
}

void handleSystemNameGet() {
  JsonDocument doc;
  doc["name"] = deviceName;

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleSystemNamePost() {
  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  if (!doc["name"].is<const char*>() || strlen(doc["name"].as<const char*>()) == 0) {
    sendJsonError(400, "name (string) is required");
    return;
  }

  deviceName = doc["name"].as<const char*>();
  saveSettings();
  Mqtt.reconfigure();  // topics and client ID are derived from the name
  restartMdns();       // and so is the .local hostname
  sendJsonResponse(200, "ok");
}

void handleSystemMqttGet() {
  JsonDocument doc;
  doc["enabled"]   = Mqtt.getEnabled();
  doc["server"]    = Mqtt.getServer();
  doc["port"]      = Mqtt.getPort();
  doc["user"]      = Mqtt.getUser();
  doc["connected"] = Mqtt.isConnected();

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleSystemWifiGet() {
  JsonDocument doc;
  if (apMode) {
    doc["ssid"] = nullptr;
    doc["connected"] = false;
    doc["apMode"] = true;
  } else {
    doc["ssid"] = WiFi.SSID();
    doc["connected"] = WiFi.status() == WL_CONNECTED;
    doc["apMode"] = false;
  }

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleSystemWifiPost() {
  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  if (!doc["ssid"].is<const char*>() || strlen(doc["ssid"].as<const char*>()) == 0) {
    sendJsonError(400, "ssid (string) is required");
    return;
  }

  wifiSsid = doc["ssid"].as<const char*>();
  if (doc["password"].is<const char*>()) {
    wifiPassword = doc["password"].as<const char*>();
  }

  saveSettings();

  // Switch networks only after this response is out; the AP (if up) stays up
  // until the new network connects, so wrong credentials can't strand us.
  sendJsonResponse(200, "ok");
  WifiMgr.requestReconnect();
}

void handleSystemMqttPost() {
  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  if (doc["enabled"].is<bool>()) {
    Mqtt.setEnabled(doc["enabled"].as<bool>());
  }

  if (doc["server"].is<const char*>()) {
    uint16_t port = doc["port"] | Mqtt.getPort();
    Mqtt.setServer(doc["server"].as<const char*>(), port);
  }

  // The GUI never receives the stored password, so a request without one
  // keeps it instead of clearing it.
  if (doc["user"].is<const char*>() || doc["password"].is<const char*>()) {
    String user = doc["user"] | Mqtt.getUser().c_str();
    String password = doc["password"] | Mqtt.getPassword().c_str();
    Mqtt.setCredentials(user.c_str(), password.c_str());
  }

  saveSettings();
  Mqtt.reconfigure();

  sendJsonResponse(200, "ok");
}
