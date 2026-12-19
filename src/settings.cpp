#include "settings.h"
#include "storage.h"

DeviceSettings Settings;
DeviceRuntime Runtime;

static bool readText(JsonVariantConst value, String& out, size_t limit) {
  if (value.isUnbound()) return true;
  if (!value.is<const char*>()) return false;
  JsonString text = value.as<JsonString>();
  if (text.size() > limit || text.size() != strlen(text.c_str())) return false;
  out = text.c_str();
  return out.length() == text.size();
}

bool DeviceSettings::decode(JsonObjectConst obj) {
  // Compile-time credentials apply only to the compile-time broker. A stored
  // server with no password can also represent an intentional password clear.
  if (!obj["mqttServer"].isUnbound()) {
    mqttUser = "";
    mqttPassword = "";
  }
  if (obj.isNull() ||
      !readText(obj["name"], name, DEVICE_NAME_MAX_BYTES) || !name.length() ||
      !readText(obj["wifiSsid"], wifiSsid, 32) ||
      !readText(obj["wifiPassword"], wifiPassword, 64) ||
      !readText(obj["mqttServer"], mqttServer, 253) ||
      !readText(obj["mqttUser"], mqttUser, 128) ||
      !readText(obj["mqttPassword"], mqttPassword, 128)) return false;
  if (!obj["mqttEnabled"].isUnbound()) {
    if (!obj["mqttEnabled"].is<bool>()) return false;
    mqttEnabled = obj["mqttEnabled"].as<bool>();
  }
  if (!obj["mqttPort"].isUnbound()) {
    if (!obj["mqttPort"].is<uint16_t>()) return false;
    mqttPort = obj["mqttPort"].as<uint16_t>();
    if (!mqttPort) return false;
  }
  if (!obj["manualMaxOnSec"].isUnbound()) {
    if (!obj["manualMaxOnSec"].is<uint32_t>()) return false;
    manualMaxOnSec = obj["manualMaxOnSec"].as<uint32_t>();
    if (manualMaxOnSec > MAX_TIMER_DURATION_SEC) return false;
  }
  return true;
}

void DeviceSettings::encode(JsonDocument& doc) const {
  doc["name"] = name;
  doc["mqttEnabled"] = mqttEnabled;
  doc["mqttServer"] = mqttServer;
  doc["mqttPort"] = mqttPort;
  doc["mqttUser"] = mqttUser;
  if (mqttPassword.length()) doc["mqttPassword"] = mqttPassword;
  doc["manualMaxOnSec"] = manualMaxOnSec;
  if (wifiSsid.length()) doc["wifiSsid"] = wifiSsid;
  if (wifiPassword.length()) doc["wifiPassword"] = wifiPassword;
}

void DeviceSettings::load() {
  File f = LittleFS.open(SETTINGS_FILE, "r");
  if (!f) return;
  JsonDocument doc;
  if (deserializeJson(doc, f)) return;
  DeviceSettings candidate;
  if (candidate.decode(doc.as<JsonObjectConst>())) {
    *this = std::move(candidate);
    return;
  }
  // Legacy files allowed longer fields. Preserve usable groups independently
  // so an invalid broker or name cannot discard WiFi or the manual limit.
  readText(doc["wifiSsid"], wifiSsid, 32);
  readText(doc["wifiPassword"], wifiPassword, 64);
  if (doc["manualMaxOnSec"].is<uint32_t>() && doc["manualMaxOnSec"].as<uint32_t>() <= MAX_TIMER_DURATION_SEC)
    manualMaxOnSec = doc["manualMaxOnSec"].as<uint32_t>();
  if (doc["name"].is<const char*>() && strlen(doc["name"].as<const char*>()) > 0)
    readText(doc["name"], name, DEVICE_NAME_MAX_BYTES);
  doc.remove("name");
  doc.remove("wifiSsid");
  doc.remove("wifiPassword");
  doc.remove("manualMaxOnSec");
  DeviceSettings broker;
  if (broker.decode(doc.as<JsonObjectConst>())) {
    mqttEnabled = broker.mqttEnabled;
    mqttServer = broker.mqttServer;
    mqttPort = broker.mqttPort;
    mqttUser = broker.mqttUser;
    mqttPassword = broker.mqttPassword;
  }
}

DeviceSettings::Result DeviceSettings::commit(const JsonDocument& doc) {
  if (doc.overflowed()) return Result::Failed;
  DeviceSettings next;
  if (!next.decode(doc.as<JsonObjectConst>())) return Result::Invalid;
  if (name == next.name && wifiSsid == next.wifiSsid && wifiPassword == next.wifiPassword &&
      mqttEnabled == next.mqttEnabled && mqttServer == next.mqttServer && mqttPort == next.mqttPort &&
      mqttUser == next.mqttUser && mqttPassword == next.mqttPassword &&
      manualMaxOnSec == next.manualMaxOnSec) return Result::Unchanged;
  if (!writeJsonAtomic(SETTINGS_FILE, doc.as<JsonVariantConst>())) return Result::Failed;
  *this = std::move(next);
  return Result::Saved;
}
