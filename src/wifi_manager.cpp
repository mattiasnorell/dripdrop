/**
 * DripDrop - WiFi connection manager implementation
 */

#include "wifi_manager.h"
#include "config.h"
#include "mqtt.h"
#include <WiFi.h>
#include <esp_task_wdt.h>

#include "settings.h"

WifiManager WifiMgr;

// Delay between requestReconnect() and applying it, so the HTTP response that
// carried the new credentials reaches the client before the radio switches.
static constexpr unsigned long WIFI_RECONNECT_DELAY_MS = 1000;

void WifiManager::begin() {
  // settings.json is the single source of truth for credentials; keep the SDK
  // from also writing them to NVS on every begin().
  WiFi.persistent(false);

  if (Settings.wifiSsid.length() == 0) {
    DD_DEBUG_WIFI("No WiFi credentials configured, starting AP mode\n");
    startFallbackAp();
    return;
  }

  DD_DEBUG_WIFI("Connecting to %s", Settings.wifiSsid.c_str());
  startStation();

  uint8_t attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < WIFI_CONNECT_TIMEOUT_SEC) {
    esp_task_wdt_reset();
    delay(1000);
    DEBUG_PRINT(".");
    attempts++;
  }
  DEBUG_PRINTLN();

  if (WiFi.status() == WL_CONNECTED) {
    DD_DEBUG_WIFI("Connected! IP: %s RSSI: %d dBm\n",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI());
    _lastStaUp = millis();
  } else {
    DD_DEBUG_WIFI("Connection failed, starting fallback AP\n");
    Mqtt.publishEvent(LogLevel::INFO, LogEvent::SYSTEM_WIFI_FAILED);
    startFallbackAp();
  }
}

void WifiManager::loop(unsigned long now) {
  if (_reconnectPending && now - _reconnectAt >= WIFI_RECONNECT_DELAY_MS) {
    _reconnectPending = false;
    if (Settings.wifiSsid.length() > 0) {
      DD_DEBUG_WIFI("Applying new credentials for %s\n", Settings.wifiSsid.c_str());
      startStation();
      // Give the new network a full fallback window before raising the AP.
      _lastStaUp = now;
      _lastStaRetry = now;
      _lastStaAttempt = now;
    }
  }

  if (Settings.wifiSsid.length() == 0) return;  // provisioning: AP only

  if (WiFi.status() == WL_CONNECTED) {
    _lastStaUp = now;
    if (Runtime.apMode) {
      DD_DEBUG_WIFI("Station connected (%s), dropping fallback AP\n",
                    WiFi.localIP().toString().c_str());
      stopFallbackAp();
    }
    return;
  }

  if (!Runtime.apMode) {
    // Station mode with auto-reconnect: give the driver a while on its own
    // before making the device reachable through the AP.
    if (now - _lastStaUp >= WIFI_AP_FALLBACK_MS) {
      DD_DEBUG_WIFI("Station down for %lus, starting fallback AP\n", WIFI_AP_FALLBACK_MS / 1000);
      Mqtt.publishEvent(LogLevel::INFO, LogEvent::SYSTEM_WIFI_FAILED);
      startFallbackAp();
      _lastStaRetry = now;
      _lastStaAttempt = now;
    }
    return;
  }

  // Fallback AP is up: retry the station now and then, unless someone is
  // using the AP (a retry scans channels and would disconnect them) — but
  // never skip it for longer than WIFI_STA_FORCED_RETRY_MS.
  if (now - _lastStaRetry >= WIFI_STA_RETRY_INTERVAL_MS) {
    _lastStaRetry = now;
    if (WiFi.softAPgetStationNum() == 0 || now - _lastStaAttempt >= WIFI_STA_FORCED_RETRY_MS) {
      _lastStaAttempt = now;
      DD_DEBUG_WIFI("Retrying station %s\n", Settings.wifiSsid.c_str());
      WiFi.begin(Settings.wifiSsid.c_str(), Settings.wifiPassword.c_str());
    }
  }
}

void WifiManager::requestReconnect() {
  _reconnectPending = true;
  _reconnectAt = millis();
}

void WifiManager::startStation() {
  // Keep the AP alongside the station while it is up, so a client configuring
  // the device through it is not cut off if the new credentials are wrong.
  WiFi.mode(Runtime.apMode ? WIFI_AP_STA : WIFI_STA);
  // Auto-reconnect only without the AP: its channel scans would disrupt AP
  // clients; loop() paces retries itself while the AP is up.
  WiFi.setAutoReconnect(!Runtime.apMode);
  WiFi.begin(Settings.wifiSsid.c_str(), Settings.wifiPassword.c_str());
}

void WifiManager::startFallbackAp() {
  Runtime.apMode = true;
  WiFi.mode(Settings.wifiSsid.length() > 0 ? WIFI_AP_STA : WIFI_AP);
  WiFi.setAutoReconnect(false);
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  DD_DEBUG_WIFI("AP started: %s (%s)\n", AP_SSID, WiFi.softAPIP().toString().c_str());
}

void WifiManager::stopFallbackAp() {
  Runtime.apMode = false;
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
}
