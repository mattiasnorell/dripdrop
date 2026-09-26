/**
 * DripDrop - Self-Update Handler (OTA pull)
 *
 * POST /system/update — the device pulls a manifest from UPDATE_BASE_URL, and if
 * it advertises a newer firmware version, downloads the webapp files (file by
 * file, preserving root-level config) and then flashes the firmware and reboots.
 *
 * Mirrors the existing push-based OTA (handlers_ota.cpp) and reuses the
 * HTTPS-with-setInsecure pattern from scenario_actions.cpp.
 */

#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Update.h>
#include <LittleFS.h>
#include <esp_task_wdt.h>
#include <memory>
#include "api_utils.h"
#include "config.h"

// Single source of truth for the update source. Swap this for a settings-backed
// value later without touching the download/flash logic below.
static String getUpdateBaseUrl() {
  return String(UPDATE_BASE_URL);
}

// Removes the loop task from the task watchdog for the lifetime of the guard.
// Every request here can block for up to UPDATE_HTTP_TIMEOUT_MS, past the
// watchdog, and the destructor re-adds it on every early-return path.
struct WatchdogPause {
  WatchdogPause()  { esp_task_wdt_delete(NULL); }
  ~WatchdogPause() { esp_task_wdt_add(NULL); }
};

// Begin a GET on `http`. For https URLs a TLS client is allocated into `tls`,
// which must outlive the request (declare it before `http`).
// Returns the HTTP status code (negative on connection error).
static int beginGet(HTTPClient& http, std::unique_ptr<WiFiClientSecure>& tls, const String& url) {
  http.setTimeout(UPDATE_HTTP_TIMEOUT_MS);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);  // GitHub release assets 302 to a CDN
  if (url.startsWith("https://")) {
    // HTTPS: cert verification skipped — standard for embedded devices
    tls.reset(new WiFiClientSecure);
    tls->setInsecure();
    tls->setHandshakeTimeout(UPDATE_HTTP_TIMEOUT_MS / 1000);  // default is 120 s
    if (!http.begin(*tls, url)) return -1;
  } else {
    if (!http.begin(url)) return -1;
  }
  return http.GET();
}

// Download `url` into `fsPath` on LittleFS, creating parent dirs as needed.
static bool downloadToFile(const String& url, const String& fsPath) {
  std::unique_ptr<WiFiClientSecure> tls;
  HTTPClient http;
  int code = beginGet(http, tls, url);
  if (code != HTTP_CODE_OK) {
    DEBUG_PRINTF("[UPD] GET %s -> %d\n", url.c_str(), code);
    http.end();
    return false;
  }

  String dir = fsPath.substring(0, fsPath.lastIndexOf('/'));
  if (dir.length() > 1) mkdirRecursive(dir);
  if (LittleFS.exists(fsPath)) LittleFS.remove(fsPath);

  File f = LittleFS.open(fsPath, "w");
  if (!f) {
    DEBUG_PRINTF("[UPD] open %s failed\n", fsPath.c_str());
    http.end();
    return false;
  }

  int written = http.writeToStream(&f);
  f.close();
  http.end();

  if (written < 0) {
    DEBUG_PRINTF("[UPD] write %s failed: %d\n", fsPath.c_str(), written);
    return false;
  }
  DEBUG_PRINTF("[UPD] %s (%d bytes)\n", fsPath.c_str(), written);
  return true;
}

// Download `url` and stream it straight into the firmware partition.
static bool downloadFirmware(const String& url) {
  std::unique_ptr<WiFiClientSecure> tls;
  HTTPClient http;
  int code = beginGet(http, tls, url);
  if (code != HTTP_CODE_OK) {
    DEBUG_PRINTF("[UPD] firmware GET -> %d\n", code);
    http.end();
    return false;
  }

  int len = http.getSize();
  if (!Update.begin(len > 0 ? (size_t)len : UPDATE_SIZE_UNKNOWN, U_FLASH)) {
    DEBUG_PRINTF("[UPD] Update.begin failed: %s\n", Update.errorString());
    http.end();
    return false;
  }

  size_t written = Update.writeStream(*http.getStreamPtr());
  bool ok = Update.end(true);
  http.end();

  if (!ok || written == 0) {
    DEBUG_PRINTF("[UPD] firmware flash failed: %s\n", Update.errorString());
    return false;
  }
  DEBUG_PRINTF("[UPD] firmware flashed: %u bytes\n", (unsigned)written);
  return true;
}

// Parse up to three dot-separated integers from `s` into out[3] (missing = 0).
// Hand-rolled with atoi to avoid pulling in the ~20 KB sscanf/strtod machinery,
// mirroring the atoi approach used in buildTimestamp().
static void parseVersion(const char* s, int out[3]) {
  out[0] = out[1] = out[2] = 0;
  for (int i = 0; i < 3 && s && *s; i++) {
    out[i] = atoi(s);            // atoi stops at the '.' separator
    const char* dot = strchr(s, '.');
    if (!dot) break;
    s = dot + 1;
  }
}

// Numeric dotted-version compare: returns true if `remote` > `current`.
static bool isNewerVersion(const char* remote, const char* current) {
  int r[3], c[3];
  parseVersion(remote, r);
  parseVersion(current, c);
  for (int i = 0; i < 3; i++) {
    if (r[i] != c[i]) return r[i] > c[i];
  }
  return false;
}

void handleSystemUpdate() {
  sendCorsHeaders();
  if (!checkApiAuth()) return;

  const String base = getUpdateBaseUrl();

  // Everything below blocks on the network, including the manifest fetch.
  WatchdogPause wdtPause;

  // 1. Fetch + parse the manifest
  String body;
  {
    std::unique_ptr<WiFiClientSecure> tls;
    HTTPClient http;
    int code = beginGet(http, tls, base + "/manifest.json");
    if (code != HTTP_CODE_OK) {
      DEBUG_PRINTF("[UPD] manifest GET -> %d\n", code);
      http.end();
      sendJsonError(502, "Failed to fetch manifest");
      return;
    }
    body = http.getString();
    http.end();
  }

  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    sendJsonError(502, "Invalid manifest");
    return;
  }

  const char* remoteVersion = doc["firmware"]["version"] | "";
  const char* fwPath = doc["firmware"]["path"] | "firmware.bin";
  if (strlen(remoteVersion) == 0) {
    sendJsonError(502, "Manifest missing firmware.version");
    return;
  }

  // 2. Only update if strictly newer
  if (!isNewerVersion(remoteVersion, FIRMWARE_VERSION)) {
    JsonDocument resp;
    resp["status"]    = "up-to-date";
    resp["current"]   = FIRMWARE_VERSION;
    resp["available"] = remoteVersion;
    String out;
    serializeJson(resp, out);
    server.send(200, "application/json", out);
    return;
  }

  // 3. Refresh the webapp file-by-file (root-level config is left untouched)
  removeDirRecursive("/webapp");
  for (JsonVariant v : doc["webapp"].as<JsonArray>()) {
    const char* rel = v.as<const char*>();
    if (!rel || strlen(rel) == 0) continue;
    String relPath = rel;
    if (relPath.startsWith("/")) relPath = relPath.substring(1);
    if (!downloadToFile(base + "/webapp/" + relPath, String("/webapp/") + relPath)) {
      sendJsonError(502, "Webapp download failed");
      return;
    }
  }

  // 4. Flash firmware last (reboots on success)
  if (!downloadFirmware(base + "/" + fwPath)) {
    sendJsonError(502, "Firmware update failed");
    return;
  }

  // 5. Success — flush the response, then reboot into the new firmware
  sendJsonResponse(200, "updating");
  server.client().stop();
  delay(500);
  ESP.restart();
}
