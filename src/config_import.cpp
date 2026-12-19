#include "config_import.h"
#include "settings.h"
#include "scenarios.h"
#include "modules.h"
#include "storage.h"

namespace {
struct Entry {
  const char* key;
  const char* staged;
  const char* path;
};
const Entry files[] = {
  {"settings", "/import.settings", SETTINGS_FILE},
  {"scenarios", "/import.scenarios", SCENARIOS_FILE},
  {"modules", "/import.modules", MODULES_FILE},
  {"relayNames", "/import.names", RELAY_NAMES_FILE}
};

bool validText(JsonVariantConst v, size_t limit) {
  return v.is<const char*>() && v.as<JsonString>().size() <= limit &&
         strlen(v.as<const char*>()) == v.as<JsonString>().size();
}

bool validModules(JsonArrayConst modules) {
  if (modules.isNull() || modules.size() > MAX_MODULES) return false;
  const char* ids[MAX_MODULES];
  unsigned count = 0;
  for (JsonObjectConst m : modules) {
    if (!validText(m["uid"], 12) || !strlen(m["uid"].as<const char*>()) ||
        !m["addr"].is<uint8_t>() || m["addr"].as<int>() < I2C_ADDR_MIN ||
        m["addr"].as<int>() > I2C_ADDR_MAX || m["addr"].as<int>() == LCD_I2C_ADDR ||
        (!m["role"].isUnbound() && (!m["role"].is<uint8_t>() || m["role"].as<int>() > ROLE_DRIVER)) ||
        (!m["version"].isUnbound() && !m["version"].is<uint8_t>()) ||
        (!m["type"].isUnbound() && !validText(m["type"], 3)) ||
        (!m["customName"].isNull() && !validText(m["customName"], 31)) ||
        (!m["unit"].isNull() && !validText(m["unit"], 4)) ||
        (!m["publish"].isUnbound() && !m["publish"].is<bool>())) return false;
    for (unsigned i = 0; i < count; ++i)
      if (!strcmp(ids[i], m["uid"].as<const char*>())) return false;
    ids[count++] = m["uid"].as<const char*>();
  }
  return true;
}

bool validBundle(JsonDocument& doc) {
  if (!doc.is<JsonObject>()) return false;
  if (!doc["settings"].isNull()) {
    JsonObject obj = doc["settings"];
    DeviceSettings candidate;
    if (!candidate.decode(obj)) return false;
    if (obj["wifiPassword"].isUnbound() && candidate.wifiSsid.length() &&
        candidate.wifiSsid == Settings.wifiSsid)
      obj["wifiPassword"] = Settings.wifiPassword;
    if (obj["mqttPassword"].isUnbound() && candidate.mqttServer.length() &&
        candidate.mqttServer == Settings.mqttServer &&
        candidate.mqttUser == Settings.mqttUser) obj["mqttPassword"] = Settings.mqttPassword;
  }
  if (!doc["scenarios"].isNull() && !Scenarios.validImport(doc["scenarios"])) return false;
  if (!doc["modules"].isNull() && !validModules(doc["modules"])) return false;
  if (!doc["relayNames"].isNull()) {
    JsonObjectConst names = doc["relayNames"];
    if (names.isNull()) return false;
    for (JsonPairConst pair : names) {
      const char* id = pair.key().c_str();
      if (strlen(id) != 1 || *id < '1' || *id > '0' + NUM_RELAYS ||
          !validText(pair.value(), 31)) return false;
    }
  }
  return !doc.overflowed();
}
}

// Before the marker, discard uncommitted staging files. After the marker,
// finish every remaining rename. Both paths can be interrupted and retried.
bool recoverConfigImport() {
  restoreInterruptedWrite(IMPORT_MARKER);
  bool committed = LittleFS.exists(IMPORT_MARKER);
  for (auto& file : files) {
    restoreInterruptedWrite(file.staged);
    if (!LittleFS.exists(file.staged)) continue;
    if (committed) {
      if (!LittleFS.rename(file.staged, file.path)) return false;
    } else if (!LittleFS.remove(file.staged)) return false;
  }
  return !committed || LittleFS.remove(IMPORT_MARKER);
}

ImportResult importConfig(JsonDocument& doc) {
  if (!validBundle(doc)) return ImportResult::Invalid;
  if (LittleFS.exists(IMPORT_MARKER) || !Scenarios.flush() || !recoverConfigImport())
    return ImportResult::Failed;
  bool staged = false;
  for (auto& file : files) {
    if (doc[file.key].isNull()) continue;
    if (!writeJsonAtomic(file.staged, doc[file.key])) {
      recoverConfigImport();
      return ImportResult::Failed;
    }
    staged = true;
  }
  if (!staged) return ImportResult::Invalid;
  if (!writeFileAtomic(IMPORT_MARKER, [](File& f) { return f.write(uint8_t('1')); })) {
    recoverConfigImport();
    return ImportResult::Failed;
  }
  Runtime.configReady = recoverConfigImport();
  return Runtime.configReady ? ImportResult::Saved : ImportResult::Failed;
}
