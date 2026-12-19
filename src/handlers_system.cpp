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
#include "net_worker.h"
#include "scenarios.h"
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
#if DRIPDROP_DIAGNOSTICS
  doc["minFreeHeap"] = ESP.getMinFreeHeap();
  doc["largestFreeBlock"] = ESP.getMaxAllocHeap();
  doc["loopStackMinBytes"] = uxTaskGetStackHighWaterMark(nullptr);
  doc["workerStackMinBytes"] = netWorkerMinStack();
  doc["workerQueuePeak"] = netWorkerPeak();
  doc["maxLoopMs"] = Runtime.maxLoopMs;
#endif
  doc["wifiConnected"] = status.wifiConnected;
  doc["wifiRssi"] = status.wifiRssi;
  doc["apMode"] = status.apMode;
  doc["ntpSynced"] = status.ntpSynced;
  doc["currentTime"] = status.currentTime;
  doc["activeRelays"] = status.activeRelays;
  doc["activeScenarios"] = status.activeScenarios;
  doc["configReady"] = Runtime.configReady;
  doc["scenarioSaveFailed"] = Scenarios.saveFailed();

  sendJson(doc);
}

void handleSystemIp() {
  server.send(200, "text/plain",
              Runtime.apMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString());
}

void handleSystemPing() {
  sendJsonResponse(200, "pong");
}

void handleSystemTime() {
  JsonDocument doc;
  time_t now = time(nullptr);
  doc["unixTime"] = now;
  doc["synced"] = Runtime.ntpSynced.load();

  if (now > MIN_VALID_UNIX_TIME) {
    struct tm timeInfo;
    localtime_r(&now, &timeInfo);

    char buffer[32];
    strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &timeInfo);
    doc["formatted"] = buffer;
    doc["dayOfWeek"] = timeInfo.tm_wday;
  }

  sendJson(doc);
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

  Runtime.ntpSynced.store(false);

  sendJsonResponse(200, "ok");
}

void handleSystemReboot() {
  if (!flushScenarios()) return;
  sendJsonResponse(200, "Rebooting...");
  Mqtt.publishEvent(LogLevel::INFO, LogEvent::SYSTEM_REBOOT);
  delay(500);
  ESP.restart();
}

void handleSystemNameGet() {
  JsonDocument doc;
  doc["name"] = Settings.name;

  sendJson(doc);
}

void handleSystemNamePost() {
  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  if (!doc["name"].is<const char*>() || strlen(doc["name"].as<const char*>()) == 0) {
    sendJsonError(400, "name (string) is required");
    return;
  }

  JsonDocument next;
  Settings.encode(next);
  next["name"] = doc["name"];
  if (!commitSettings(next)) return;
  Mqtt.reconfigure();  // topics and client ID are derived from the name
  restartMdns();       // and so is the .local hostname
  sendJsonResponse(200, "ok");
}

void handleSystemMqttGet() {
  JsonDocument doc;
  doc["enabled"]   = Settings.mqttEnabled;
  doc["server"]    = Settings.mqttServer;
  doc["port"]      = Settings.mqttPort;
  doc["user"]      = Settings.mqttUser;
  doc["connected"] = Mqtt.isConnected();

  sendJson(doc);
}

void handleSystemWifiGet() {
  JsonDocument doc;
  if (Runtime.apMode) {
    doc["ssid"] = nullptr;
    doc["connected"] = false;
    doc["apMode"] = true;
  } else {
    doc["ssid"] = WiFi.SSID();
    doc["connected"] = WiFi.status() == WL_CONNECTED;
    doc["apMode"] = false;
  }

  sendJson(doc);
}

void handleSystemWifiPost() {
  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  if (!doc["ssid"].is<const char*>() || strlen(doc["ssid"].as<const char*>()) == 0) {
    sendJsonError(400, "ssid (string) is required");
    return;
  }

  JsonDocument next;
  Settings.encode(next);
  next["wifiSsid"] = doc["ssid"];
  if (!doc["password"].isUnbound()) next["wifiPassword"] = doc["password"];
  if (!commitSettings(next)) return;

  // Switch networks only after this response is out; the AP (if up) stays up
  // until the new network connects, so wrong credentials can't strand us.
  sendJsonResponse(200, "ok");
  WifiMgr.requestReconnect();
}

void handleSystemMqttPost() {
  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  JsonDocument next;
  Settings.encode(next);
  const struct { const char* api; const char* key; } fields[] = {
    {"enabled", "mqttEnabled"}, {"server", "mqttServer"}, {"port", "mqttPort"},
    {"user", "mqttUser"}, {"password", "mqttPassword"}
  };
  for (auto field : fields) {
    if (!doc[field.api].isUnbound()) next[field.key] = doc[field.api];
  }
  if (!commitSettings(next)) return;
  Mqtt.reconfigure();
  sendJsonResponse(200, "ok");
}
