/**
 * DripDrop - WiFi connection manager
 *
 * Keeps the device reachable no matter what the network does:
 *   - No credentials: AP only (provisioning).
 *   - Credentials: connect as a station. If the station link is down for
 *     WIFI_AP_FALLBACK_MS (or never came up at boot) the fallback AP is raised
 *     alongside it, and the station keeps retrying every
 *     WIFI_STA_RETRY_INTERVAL_MS. Once the station reconnects the AP is dropped.
 *
 * The station retry is skipped while a client is connected to the AP: a retry
 * scans every channel, which would drop whoever is using the AP right now.
 * It still happens every WIFI_STA_FORCED_RETRY_MS, so a client that stays
 * connected can't keep the device off its network indefinitely.
 *
 * Reads the wifiSsid / wifiPassword globals and owns the apMode global.
 */

#ifndef DRIPDROP_WIFI_MANAGER_H
#define DRIPDROP_WIFI_MANAGER_H

#include <Arduino.h>

class WifiManager {
public:
  /**
   * Connect at boot. Blocks for up to WIFI_CONNECT_TIMEOUT_SEC while the
   * station connects, then falls back to the AP.
   */
  void begin();

  /**
   * Non-blocking state machine step. Call every loop().
   */
  void loop(unsigned long now);

  /**
   * Switch to the current wifiSsid / wifiPassword on the next loop() after a
   * short delay, so the HTTP response that triggered it is sent first. The AP
   * (if up) stays up until the new network is connected.
   */
  void requestReconnect();

private:
  void startStation();
  void startFallbackAp();
  void stopFallbackAp();

  unsigned long _lastStaUp = 0;       // last loop() with the station connected
  unsigned long _lastStaRetry = 0;    // last retry check while the AP is up
  unsigned long _lastStaAttempt = 0;  // last station retry actually made
  unsigned long _reconnectAt = 0;     // when to apply a requestReconnect()
  bool _reconnectPending = false;
};

extern WifiManager WifiMgr;

#endif // DRIPDROP_WIFI_MANAGER_H
