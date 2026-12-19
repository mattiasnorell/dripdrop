/**
 * DripDrop Configuration
 * 
 * This file contains all configurable parameters for the DripDrop irrigation system.
 * 
 * For local/private overrides, create 'src/config_local.h' (gitignored) and
 * #define any of the #ifndef-guarded macros below (AP_SSID, API_KEY,
 * TIMEZONE_POSIX, ...). It is included first, so its values replace the
 * defaults. The constexpr settings can only be changed here.
 */

#ifndef DRIPDROP_CONFIG_H
#define DRIPDROP_CONFIG_H

#include <Arduino.h>

// Local overrides first, so the #ifndef defaults below don't redefine them.
#if __has_include("config_local.h")
  #include "config_local.h"
#endif

// =============================================================================
// WiFi Configuration
// =============================================================================

// Access Point (fallback) credentials
#ifndef AP_SSID
  #define AP_SSID "DripDrop"
#endif

#ifndef AP_PASSWORD
  #define AP_PASSWORD "dripdrop123"  // Min 8 characters for WPA2
#endif

// WiFi connection settings
constexpr uint8_t WIFI_CONNECT_TIMEOUT_SEC = 30;

// Station link down this long while running -> raise the fallback AP too
constexpr unsigned long WIFI_AP_FALLBACK_MS = 120000;

// While the fallback AP is up, retry the station this often (skipped while a
// client is connected to the AP)
constexpr unsigned long WIFI_STA_RETRY_INTERVAL_MS = 60000;

// ...but retry at least this often even with AP clients, so a phone that
// auto-joins the AP and stays can't keep the device off the network for good
constexpr unsigned long WIFI_STA_FORCED_RETRY_MS = 600000;

// =============================================================================
// Network Configuration
// =============================================================================

// mDNS hostname (accessible as hostname.local) when the device name gives none.
// Normally the hostname is derived from the device name, so several devices on
// one network don't collide.
constexpr const char* MDNS_HOSTNAME = "dripdrop";

constexpr size_t DEVICE_NAME_MAX_BYTES = 63;

// Web server port
constexpr uint16_t HTTP_PORT = 80;

// =============================================================================
// Device Discovery (UDP)
// =============================================================================

// UDP port for device discovery (listen + announce). Must match the central
// discovery service.
constexpr uint16_t DISCOVERY_PORT = 4210;
constexpr uint32_t DISCOVERY_POLL_MS = 50;

// How often to broadcast an unsolicited heartbeat announce (milliseconds)
constexpr unsigned long DISCOVERY_HEARTBEAT_INTERVAL_MS = 15000;

// =============================================================================
// MQTT Configuration
// =============================================================================

// MQTT broker address and port
#ifndef MQTT_SERVER
  #define MQTT_SERVER ""
#endif

#ifndef MQTT_PORT
  #define MQTT_PORT 1883
#endif

// MQTT credentials (optional)
#ifndef MQTT_USER
  #define MQTT_USER ""
#endif

#ifndef MQTT_PASSWORD
  #define MQTT_PASSWORD ""
#endif

// Reconnect backoff: starts at the interval and doubles per failed attempt up
// to the max. DNS, TCP connect and CONNACK run on the network worker.
constexpr unsigned long MQTT_RECONNECT_INTERVAL_MS     = 15000;
constexpr unsigned long MQTT_RECONNECT_MAX_INTERVAL_MS = 300000;
constexpr uint8_t       MQTT_CONNECT_TIMEOUT_SEC       = 2;

// Periodic full-state publish interval
constexpr unsigned long MQTT_STATE_INTERVAL_MS = 60000;

// PubSubClient buffer size (needs room for JSON payloads)
constexpr uint16_t MQTT_BUFFER_SIZE = 512;

// =============================================================================
// API Authentication (optional)
// =============================================================================

// Set to true to require API key for all requests
#ifndef API_AUTH_ENABLED
  #define API_AUTH_ENABLED false
#endif

// API key - change this to a secure random string
#ifndef API_KEY
  #define API_KEY "change-me-to-a-secure-key"
#endif

// Header name for API key
constexpr const char* API_KEY_HEADER = "X-API-Key";

// Largest JSON request body parseJsonBody() accepts (413 above this).
// /config/import carries every config file at once, so it gets more room.
constexpr size_t MAX_JSON_BODY_LEN        = 8192;
constexpr size_t MAX_CONFIG_IMPORT_BODY_LEN = 32768;

// =============================================================================
// NTP Time Configuration
// =============================================================================

// NTP servers (primary and backup)
constexpr const char* NTP_SERVER_PRIMARY = "pool.ntp.org";
constexpr const char* NTP_SERVER_SECONDARY = "time.nist.gov";

// POSIX TZ string: standard offset plus the DST switch rules, so the clock
// moves between winter and summer time on the right dates. Note the inverted
// sign (CET-1 means UTC+1). Default: Central European Time — last Sunday in
// March 02:00 to last Sunday in October 03:00.
// Examples: "GMT0BST,M3.5.0/1,M10.5.0" (UK), "EST5EDT,M3.2.0,M11.1.0" (US East)
#ifndef TIMEZONE_POSIX
  #define TIMEZONE_POSIX "CET-1CEST,M3.5.0,M10.5.0/3"
#endif

// =============================================================================
// Hardware Configuration
// =============================================================================

// Number of relays supported
constexpr uint8_t NUM_RELAYS = 4;

// Relay GPIO pins (active LOW - relay typically pulls LOW to activate)
// Using GPIO 25, 26, 27, 32 — safe on all ESP32 DevKit variants.
// Strapping pins to avoid: 0 (boot mode), 2 (boot/LED), 5, 12, 15.
// Also avoid 6-11 (SPI flash), 34-39 (input-only, no output driver).
constexpr uint8_t RELAY_PINS[NUM_RELAYS] = {25, 26, 27, 32};

// Relay logic level (true = active HIGH, false = active LOW)
// Most relay modules are active LOW
constexpr bool RELAY_ACTIVE_HIGH = false;

// =============================================================================
// Scenario Configuration
// =============================================================================

// Maximum number of scenarios
constexpr uint8_t MAX_SCENARIOS = 16;

// Maximum number of I²C sensor modules
constexpr uint8_t MAX_MODULES = 8;

// Minimum plausible Unix timestamp (2001-09-09); used to detect valid NTP sync
constexpr time_t MIN_VALID_UNIX_TIME = 1000000000;

// Maximum timer duration in seconds (default: 24 hours)
constexpr uint32_t MAX_TIMER_DURATION_SEC = 86400;

// Default failsafe for manual ON (REST/MQTT): the relay turns itself off after
// this many seconds. Configurable via /system/relays; 0 = no limit.
constexpr uint32_t DEFAULT_MANUAL_MAX_ON_SEC = 3600;

// Maximum scenario action duration in seconds (default: 4 hours)
constexpr uint16_t MAX_SCENARIO_DURATION_SEC = 14400;

// Per-scenario structure limits (enforced by parse() on add/update/load)
constexpr uint8_t  SCENARIO_MAX_CONDITIONS  = 8;
constexpr uint8_t  SCENARIO_MAX_ACTIONS     = 8;
constexpr uint16_t SCENARIO_MAX_NAME_LEN    = 64;
constexpr uint16_t SCENARIO_MAX_ROW_LEN     = 32;  // display rows (LCD shows 20)
constexpr uint16_t SCENARIO_MAX_UID_LEN     = 32;

// Upper bound on the serialized size of all scenarios together. The typed runtime
// representation and JSON parsing buffers have separate RAM costs.
constexpr size_t   SCENARIOS_MAX_JSON_BYTES = 16384;

// Pending jobs (callUrl requests, broker connections) for the background network
// worker; further jobs are dropped while it is full.
constexpr uint8_t  NET_WORKER_QUEUE_SIZE    = 8;

// callUrl action limits. Requests run on the network worker task, so these
// bound how long one slow host holds up the requests queued behind it.
constexpr uint32_t CALL_URL_CONNECT_TIMEOUT_MS   = 2000;
constexpr uint32_t CALL_URL_HANDSHAKE_TIMEOUT_SEC = 3;
constexpr uint32_t CALL_URL_TIMEOUT_MS      = 2500;
constexpr uint16_t CALL_URL_MAX_URL_LEN     = 256;
constexpr uint16_t CALL_URL_MAX_HEADERS_LEN = 512;
constexpr uint16_t CALL_URL_MAX_BODY_LEN    = 512;

// =============================================================================
// Timing Configuration
// =============================================================================

// How often to evaluate scenarios (milliseconds)
constexpr unsigned long SCENARIO_CHECK_INTERVAL_MS = 5000;

// Watchdog timeout in milliseconds
constexpr unsigned long WATCHDOG_TIMEOUT_MS = 8000;

// =============================================================================
// Debug Configuration
// =============================================================================

// Additional heap, task and loop measurements in /system/status
#ifndef DRIPDROP_DIAGNOSTICS
  #define DRIPDROP_DIAGNOSTICS 0
#endif

// Enable/disable debug output (set to 0 for production)
#ifndef DEBUG_ENABLED
  #define DEBUG_ENABLED 1
#endif

// Serial baud rate
constexpr unsigned long SERIAL_BAUD_RATE = 115200;

// Debug macros with category support
#if DEBUG_ENABLED
  #define DEBUG_PRINT(x) Serial.print(x)
  #define DEBUG_PRINTLN(x) Serial.println(x)
  #define DEBUG_PRINTF(fmt, ...) Serial.printf(fmt, ##__VA_ARGS__)
  #define DEBUG_RELAY(fmt, ...) Serial.printf("[RELAY] " fmt, ##__VA_ARGS__)
  #define DEBUG_SCENARIO(fmt, ...) Serial.printf("[SCENARIO] " fmt, ##__VA_ARGS__)
  #define DD_DEBUG_WIFI(fmt, ...) Serial.printf("[WIFI] " fmt, ##__VA_ARGS__)
  #define DEBUG_API(fmt, ...) Serial.printf("[API] " fmt, ##__VA_ARGS__)
#else
  #define DEBUG_PRINT(x)
  #define DEBUG_PRINTLN(x)
  #define DEBUG_PRINTF(fmt, ...)
  #define DEBUG_RELAY(fmt, ...)
  #define DEBUG_SCENARIO(fmt, ...)
  #define DD_DEBUG_WIFI(fmt, ...)
  #define DEBUG_API(fmt, ...)
#endif

// =============================================================================
// Display Configuration (LCD2004 I2C)
// =============================================================================

// I2C address of PCF8574 backpack: 0x27 (PCF8574T) or 0x3F (PCF8574AT)
#ifndef LCD_I2C_ADDR
  #define LCD_I2C_ADDR 0x27
#endif

// Backlight auto-off after N seconds of inactivity (0 = always on)
constexpr uint16_t DISPLAY_BACKLIGHT_TIMEOUT_SECS = 0;

// How often to refresh the display (milliseconds)
constexpr unsigned long DISPLAY_UPDATE_INTERVAL_MS = 1000;

// =============================================================================
// Version Information
// =============================================================================

#define FIRMWARE_VERSION "4.7.5"
#define FIRMWARE_NAME "DripDrop"

// =============================================================================
// Self-Update (OTA pull)
// =============================================================================

// Base URL the device pulls updates from (no trailing slash). Expects
// <UPDATE_BASE_URL>/manifest.json, <UPDATE_BASE_URL>/firmware.bin and
// <UPDATE_BASE_URL>/webapp/<file> to be available. Override in config_local.h.
#ifndef UPDATE_BASE_URL
  #define UPDATE_BASE_URL "https://github.com/mattiasnorell/dripdrop/releases/latest/download"
#endif

// Per-request timeout for update downloads
constexpr uint32_t UPDATE_HTTP_TIMEOUT_MS = 15000;

// =============================================================================
// Storage
// =============================================================================

// LittleFS file for persisted settings
constexpr const char* SETTINGS_FILE = "/settings.json";

// LittleFS file for custom relay names
constexpr const char* RELAY_NAMES_FILE = "/relay_names.json";

#endif // DRIPDROP_CONFIG_H
