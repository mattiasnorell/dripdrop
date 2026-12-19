#include "api_utils.h"
#include "config_import.h"
#include "scenarios.h"
#include "modules.h"
#include "timers.h"
#include "storage.h"
#include <LittleFS.h>

static bool streamConfigFile(const char* path) {
  if (!LittleFS.exists(path)) {
    server.sendContent("null");
    return true;
  }
  File f = LittleFS.open(path, "r");
  if (!f || !f.size()) return false;
  char chunk[512];
  size_t remaining = f.size();
  while (remaining) {
    size_t n = f.readBytes(chunk, min(remaining, sizeof(chunk)));
    if (!n) return false;
    server.sendContent(chunk, n);
    remaining -= n;
    Timers.check(millis());
  }
  return true;
}

void handleConfigExport() {
  if (LittleFS.exists(IMPORT_MARKER)) {
    sendJsonError(503, "Reboot to complete pending import");
    return;
  }
  if (!flushScenarios()) return;
  JsonDocument settings;
  if (LittleFS.exists(SETTINGS_FILE)) {
    File f = LittleFS.open(SETTINGS_FILE, "r");
    if (!f || deserializeJson(settings, f) || !settings.is<JsonObject>()) {
      sendJsonError(500, "Cannot read settings");
      return;
    }
    settings.remove("wifiPassword");
    settings.remove("mqttPassword");
  }
  String json;
  size_t expected = measureJson(settings);
  if (!json.reserve(expected) || serializeJson(settings, json) != expected || json.length() != expected) {
    sendJsonError(503, "Insufficient memory");
    return;
  }
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  server.sendContent(R"({"settings":)");
  server.sendContent(json);
  const struct { const char* key; const char* path; } files[] = {
    {R"(,"scenarios":)", SCENARIOS_FILE}, {R"(,"modules":)", MODULES_FILE},
    {R"(,"relayNames":)", RELAY_NAMES_FILE}
  };
  for (auto& file : files) {
    server.sendContent(file.key);
    if (!streamConfigFile(file.path)) {
      server.client().stop(); // abort an incomplete transfer
      return;
    }
  }
  server.sendContent("}");
  server.sendContent("");
}

void handleConfigImport() {
  JsonDocument doc;
  if (!parseJsonBody(doc, MAX_CONFIG_IMPORT_BODY_LEN)) return;
  switch (importConfig(doc)) {
    case ImportResult::Invalid: sendJsonError(400, "Invalid configuration"); return;
    case ImportResult::Failed: sendJsonError(500, "Cannot save configuration"); return;
    case ImportResult::Saved: break;
  }
  sendJsonResponse(200, "Rebooting...");
  delay(500);
  ESP.restart();
}
