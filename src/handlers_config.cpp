/**
 * DripDrop - Config Export/Import Handlers
 *
 * GET  /config/export  — returns all config files bundled as one JSON object.
 *                        Passwords (WiFi, MQTT) are left out.
 * POST /config/import  — restores config files from a bundled JSON, then reboots.
 *                        Passwords missing from it are kept from this device.
 */

#include "api_utils.h"
#include "config.h"
#include "scenarios.h"
#include "modules.h"
#include "storage.h"
#include "mqtt.h"
#include <LittleFS.h>

static void loadFileIntoDoc(JsonDocument& out, const char* key, const char* path) {
  File f = LittleFS.open(path, "r");
  if (!f) {
    out[key] = nullptr;
    return;
  }
  JsonDocument tmp;
  deserializeJson(tmp, f);
  f.close();
  out[key].set(tmp.as<JsonVariant>());
}

void handleConfigExport() {
  JsonDocument doc;
  loadFileIntoDoc(doc, "settings",   SETTINGS_FILE);
  loadFileIntoDoc(doc, "scenarios",  SCENARIOS_FILE);
  loadFileIntoDoc(doc, "modules",    MODULES_FILE);
  loadFileIntoDoc(doc, "relayNames", RELAY_NAMES_FILE);

  // Secrets stay on the device; import puts them back (see below).
  JsonObject settings = doc["settings"];
  settings.remove("wifiPassword");
  settings.remove("mqttPassword");

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleConfigImport() {
  JsonDocument doc;
  if (!parseJsonBody(doc, MAX_CONFIG_IMPORT_BODY_LEN)) return;

  // Exports carry no passwords. Keep this device's own where the backup
  // points at the same network / broker, so restoring a backup to the device
  // it came from doesn't log it out of WiFi and MQTT.
  JsonObject settings = doc["settings"];
  if (!settings.isNull()) {
    if (!settings["wifiPassword"].is<const char*>() && wifiPassword.length() > 0 &&
        wifiSsid == (settings["wifiSsid"] | "")) {
      settings["wifiPassword"] = wifiPassword;
    }
    if (!settings["mqttPassword"].is<const char*>() && Mqtt.getPassword().length() > 0 &&
        Mqtt.getServer() == (settings["mqttServer"] | "") &&
        Mqtt.getUser() == (settings["mqttUser"] | "")) {
      settings["mqttPassword"] = Mqtt.getPassword();
    }
  }

  struct { const char* key; const char* path; } files[] = {
    {"settings",   SETTINGS_FILE},
    {"scenarios",  SCENARIOS_FILE},
    {"modules",    MODULES_FILE},
    {"relayNames", RELAY_NAMES_FILE},
  };

  for (auto& entry : files) {
    if (doc[entry.key].isNull()) continue;
    writeJsonAtomic(entry.path, doc[entry.key]);
  }

  sendJsonResponse(200, "Rebooting...");
  delay(500);
  ESP.restart();
}
