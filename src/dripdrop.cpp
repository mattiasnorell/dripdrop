/**
 * DripDrop - Automated Irrigation System
 *
 * ESP32-based irrigation controller with WiFi connectivity,
 * web API, scenario-based automation, and NTP time synchronization.
 *
 * Features:
 * - Control up to 4 irrigation relays
 * - Scenario-based if-this-then-that automation
 * - One-time timer support
 * - Manual relay control via REST API
 * - I2C sensor board integration
 * - NTP time synchronization
 * - OTA firmware updates
 * - mDNS discovery (dripdrop.local)
 * - LittleFS persistence
 * - WiFi auto-reconnection
 *
 * Requires Arduino ESP32 core v2.x+ (for UriBraces path parameter support).
 *
 * @version 4.7.1
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoJson.h>
#include <time.h>
#include <esp_task_wdt.h>
#include <LittleFS.h>

#include "config.h"
#include "types.h"
#include "relays.h"
#include "timers.h"
#include "scenarios.h"
#include "modules.h"
#include "mqtt.h"
#include "AppHtml.h"
#include "api_utils.h"
#include "display.h"
#include "routes.h"
#include "DeviceDiscovery.h"
#include "storage.h"
#include "wifi_manager.h"
#include "net_worker.h"

// =============================================================================
// Global Objects
// =============================================================================

WebServer server(HTTP_PORT);

// =============================================================================
// Global State
// =============================================================================

static unsigned long lastScenarioCheck = 0;
bool ntpSynced = false;
bool apMode = false;
String deviceName = "dripdrop";
String hostname = MDNS_HOSTNAME;
String wifiSsid = "";
String wifiPassword = "";

// =============================================================================
// Forward Declarations — Setup & Loop Helpers
// =============================================================================

void setupMdns();
void setupNtp();
void setupWatchdog();
void loadSettings();

// HTTP route registration + handler declarations live in routes.cpp / routes.h.

// =============================================================================
// Setup
// =============================================================================

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  delay(100);

  DEBUG_PRINTLN(F("\n\n========================================"));
  DEBUG_PRINTF("%s v%s\n", FIRMWARE_NAME, FIRMWARE_VERSION);
  DEBUG_PRINTLN(F("========================================\n"));

  if (!LittleFS.begin(true)) {
    DEBUG_PRINTLN(F("LittleFS mount failed!"));
  } else {
    DEBUG_PRINTLN(F("LittleFS mounted"));
    // Complete any config write a power cut interrupted, before loading.
    for (const char* path : { SETTINGS_FILE, SCENARIOS_FILE, MODULES_FILE, RELAY_NAMES_FILE }) {
      restoreInterruptedWrite(path);
    }
  }

  Relays.begin();
  // Every relay change (API, MQTT, timer, scenario) is reported from here.
  Relays.onChange([](uint8_t relayId) { Mqtt.publishRelayState(relayId); });
  Timers.begin();
  Scenarios.begin();
  Modules.begin();
  Display.begin();
  loadSettings();
  Mqtt.begin();

  setupWatchdog();
  netWorkerBegin();
  WifiMgr.begin();
  setupMdns();
  setupNtp();

  Discovery.begin();

  setupRoutes();

  const char* headersToCollect[] = { API_KEY_HEADER };
  server.collectHeaders(headersToCollect, 1);
  server.begin();

  DEBUG_PRINTLN(F("\n========================================"));
  DEBUG_PRINTLN(F("Setup complete! Server running."));
  DEBUG_PRINTF("IP Address: %s\n",
               apMode ? WiFi.softAPIP().toString().c_str()
                      : WiFi.localIP().toString().c_str());
  DEBUG_PRINTF("Free heap: %lu bytes\n", ESP.getFreeHeap());
  DEBUG_PRINTLN(F("========================================\n"));

  Mqtt.publishEvent(LogLevel::INFO, LogEvent::SYSTEM_BOOT);
}

// =============================================================================
// Main Loop
// =============================================================================

void loop() {
  server.handleClient();

  unsigned long now = millis();
  time_t currentTime = time(nullptr);

  Discovery.handle(now);

  WifiMgr.loop(now);

  if (now - lastScenarioCheck >= SCENARIO_CHECK_INTERVAL_MS) {
    lastScenarioCheck = now;

    Scenarios.check(currentTime);
    Timers.check(currentTime);
  }

  // NTP resync is handled automatically in the background by the SNTP client
  // configured in setupNtp(); no periodic action is required here.

  Scenarios.maybeSave(now);
  // A reconnect attempt can block for several seconds (connect + CONNACK
  // wait); give it a full watchdog period of its own.
  esp_task_wdt_reset();
  Mqtt.loop(now);

  static unsigned long lastDisplayMs = 0;
  if (now - lastDisplayMs >= DISPLAY_UPDATE_INTERVAL_MS) {
    lastDisplayMs = now;

    // Rebuild the IP/host string only when the connection state changes —
    // toString() allocates a String, so we avoid doing it every second.
    static String displayIp;
    static String ipHostname;
    static bool ipApMode = true;
    static wl_status_t ipWifiStatus = (wl_status_t)0xFF;
    wl_status_t st = WiFi.status();
    if (displayIp.length() == 0 || apMode != ipApMode || st != ipWifiStatus ||
        ipHostname != hostname) {
      ipApMode = apMode;
      ipWifiStatus = st;
      ipHostname = hostname;
      displayIp = apMode ? hostname + ".local"
                         : WiFi.localIP().toString();
    }
    Display.update(currentTime, apMode, displayIp);
  }

  esp_task_wdt_reset();
}

// =============================================================================
// Setup Functions
// =============================================================================


// Hostname for a device name: lowercase a-z, 0-9 and '-' (anything else
// becomes '-', runs collapse), no leading/trailing '-', at most 63 chars.
// Falls back to MDNS_HOSTNAME if nothing usable is left.
static String hostnameFromName(const String& name) {
  String host;
  host.reserve(name.length());
  for (size_t i = 0; i < name.length() && host.length() < 63; i++) {
    char c = tolower(static_cast<unsigned char>(name[i]));
    bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    if (ok) {
      host += c;
    } else if (host.length() > 0 && !host.endsWith("-")) {
      host += '-';
    }
  }
  while (host.endsWith("-")) host.remove(host.length() - 1);
  return host.length() > 0 ? host : String(MDNS_HOSTNAME);
}

void setupMdns() {
  hostname = hostnameFromName(deviceName);
  if (MDNS.begin(hostname.c_str())) {
    DEBUG_PRINTF("mDNS started: %s.local\n", hostname.c_str());
    MDNS.addService("http", "tcp", HTTP_PORT);
    MDNS.addService("dripdrop", "tcp", HTTP_PORT);
  } else {
    DEBUG_PRINTLN(F("mDNS failed to start"));
  }
}

void restartMdns() {
  MDNS.end();
  setupMdns();
}

static time_t buildTimestamp() {
  // Parse __DATE__ ("Jun  6 2026") and __TIME__ ("14:30:00") into a Unix timestamp.
  // Hand-parsed with atoi instead of sscanf — the scanf family pulls in ~17 KB of
  // newlib code that would otherwise only be used by this one-shot boot call.
  static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  char mon[4] = { __DATE__[0], __DATE__[1], __DATE__[2], '\0' };
  int day  = atoi(__DATE__ + 4);  // atoi skips the leading space for single-digit days
  int year = atoi(__DATE__ + 7);
  int hour = atoi(__TIME__);      // atoi stops at the ':' separators
  int min  = atoi(__TIME__ + 3);
  int sec  = atoi(__TIME__ + 6);
  struct tm t = {};
  t.tm_year  = year - 1900;
  const char* mp = strstr(months, mon);
  t.tm_mon   = mp ? (int)(mp - months) / 3 : 0;
  t.tm_mday  = day;
  t.tm_hour  = hour;
  t.tm_min   = min;
  t.tm_sec   = sec;
  t.tm_isdst = -1;
  return mktime(&t);
}

void setupNtp() {
  // configTzTime (not configTime) so DST follows the calendar instead of
  // being applied as a fixed offset all year. It sets TZ before the mktime()
  // in buildTimestamp() below, so the fallback is interpreted as local time.
  configTzTime(TIMEZONE_POSIX, NTP_SERVER_PRIMARY, NTP_SERVER_SECONDARY);

  // Set clock to compile-time as fallback so scenarios run even without NTP.
  // The SNTP client will silently overwrite this with real time once it syncs.
  time_t fallback = buildTimestamp();
  struct timeval tv = { fallback, 0 };
  settimeofday(&tv, nullptr);
  ntpSynced = true;

  DEBUG_PRINTF("Fallback time set to build timestamp: %ld\n", (long)fallback);
  DEBUG_PRINTLN(F("NTP configured"));
}

void setupWatchdog() {
  esp_err_t err = esp_task_wdt_init(WATCHDOG_TIMEOUT_MS / 1000, true);
  if (err != ESP_OK) {
    DEBUG_PRINTF("Watchdog config failed: %d\n", err);
    return;
  }

  err = esp_task_wdt_add(NULL);
  if (err != ESP_OK) {
    DEBUG_PRINTF("Watchdog task add failed: %d\n", err);
  } else {
    DEBUG_PRINTF("Watchdog enabled (%lus timeout)\n", WATCHDOG_TIMEOUT_MS / 1000);
  }
}

void loadSettings() {
  File file = LittleFS.open(SETTINGS_FILE, "r");
  if (!file) return;

  JsonDocument doc;
  if (deserializeJson(doc, file) == DeserializationError::Ok) {
    if (doc["name"].is<const char*>())      deviceName = doc["name"].as<const char*>();

    if (doc["mqttEnabled"].is<bool>())        Mqtt.setEnabled(doc["mqttEnabled"].as<bool>());
    if (doc["mqttServer"].is<const char*>()) Mqtt.setServer(doc["mqttServer"].as<const char*>(), doc["mqttPort"] | MQTT_PORT);
    if (doc["mqttUser"].is<const char*>())   Mqtt.setCredentials(doc["mqttUser"].as<const char*>(), doc["mqttPassword"] | "");

    if (doc["manualMaxOnSec"].is<uint32_t>() && doc["manualMaxOnSec"].as<uint32_t>() <= MAX_TIMER_DURATION_SEC) {
      Timers.setManualMaxOnSec(doc["manualMaxOnSec"].as<uint32_t>());
    }

    if (doc["wifiSsid"].is<const char*>())     wifiSsid = doc["wifiSsid"].as<const char*>();
    if (doc["wifiPassword"].is<const char*>()) wifiPassword = doc["wifiPassword"].as<const char*>();
  }
  file.close();
  DEBUG_PRINTF("Settings loaded (name=%s)\n", deviceName.c_str());
}

void saveSettings() {
  JsonDocument doc;
  doc["name"]     = deviceName;

  doc["mqttEnabled"]  = Mqtt.getEnabled();
  if (Mqtt.getServer().length() > 0) {
    doc["mqttServer"]   = Mqtt.getServer();
    doc["mqttPort"]     = Mqtt.getPort();
    doc["mqttUser"]     = Mqtt.getUser();
    if (Mqtt.getPassword().length() > 0) doc["mqttPassword"] = Mqtt.getPassword();
  }

  doc["manualMaxOnSec"] = Timers.getManualMaxOnSec();

  if (wifiSsid.length() > 0)     doc["wifiSsid"]     = wifiSsid;
  if (wifiPassword.length() > 0) doc["wifiPassword"] = wifiPassword;

  writeJsonAtomic(SETTINGS_FILE, doc.as<JsonVariantConst>());
}
