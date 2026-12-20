/**
 * DripDrop - Module HTTP Handlers
 *
 * Handles: /modules, /modules/scan, /modules/{uid}/register,
 *          /modules/{uid}, /modules/{uid}/reading, /modules/{uid}/command
 */

#include "api_utils.h"
#include "modules.h"
#include "timers.h"
#include <esp_task_wdt.h>

void handleModuleList() {
  JsonDocument output;
  Modules.registeredJson(output);
  sendJson(output);
}

void handleModuleScan() {
  // Preserve the single-response API while servicing timers between probes.
  Modules.beginScan();
  while (Modules.scanStep()) {
    Timers.check(millis());
    esp_task_wdt_reset();
    yield();
  }
  JsonDocument output;
  Modules.scanJson(output);
  sendJson(output);
}

void handleModuleRegister() {
  String uid = server.pathArg(0);
  if (!Modules.registerModule(uid.c_str())) {
    if (Modules.writeFailed()) sendJsonError(500, "Cannot save modules");
    else sendJsonError(409, "Already registered or not found in last scan");
    return;
  }
  sendJsonResponse(200, "Registered");
}

void handleModuleRemove() {
  String uid = server.pathArg(0);
  if (!Modules.removeModule(uid.c_str())) {
    if (Modules.writeFailed()) sendJsonError(500, "Cannot save modules");
    else sendJsonError(404, "Not found");
    return;
  }
  sendJsonResponse(200, "Removed");
}

void handleModuleUpdate() {
  String uid = server.pathArg(0);

  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  switch (Modules.update(uid.c_str(), doc.as<JsonObjectConst>())) {
    case ModuleManager::UpdateResult::Missing: sendJsonError(404, "Module not found"); break;
    case ModuleManager::UpdateResult::Invalid: sendJsonError(400, "Invalid module fields"); break;
    case ModuleManager::UpdateResult::Failed: sendJsonError(500, "Cannot save modules"); break;
    case ModuleManager::UpdateResult::Ok: sendJsonResponse(200, "Module updated"); break;
  }
}

void handleModuleCommand() {
  String uid = server.pathArg(0);
  uint8_t addr = Modules.addrForUid(uid.c_str());
  if (addr == 0) {
    sendJsonError(404, "Module not registered");
    return;
  }

  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  if (!doc["cmd"].is<uint8_t>()) {
    sendJsonError(400, "cmd must be 0-255");
    return;
  }

  uint8_t cmd = doc["cmd"].as<int>();
  if (!Modules.commandModule(uid.c_str(), cmd)) {
    sendJsonError(422, "Command failed");
    return;
  }

  sendJsonResponse(200, "OK");
}

// Read each registered sensor once. A failed read only affects its own row.
void handleModuleReadings() {
  JsonDocument doc;
  JsonArray rows = doc.to<JsonArray>();
  ModuleInfo info;
  for (uint8_t i = 0; Modules.getRegistered(i, info); ++i) {
    if (info.role != ROLE_SENSOR) continue;
    JsonObject row = rows.add<JsonObject>();
    row["uid"] = info.uid;
    SensorResponse resp;
    if (Modules.readModule(info.addr, resp)) row["value"] = resp.value;
    else row["value"] = nullptr;
    Timers.check(millis());
    esp_task_wdt_reset();
    yield();
  }
  sendJson(doc);
}

void handleModuleReading() {
  String uid = server.pathArg(0);
  uint8_t addr = Modules.addrForUid(uid.c_str());
  if (addr == 0) {
    sendJsonError(404, "Module not registered");
    return;
  }

  SensorResponse resp;
  if (!Modules.readModule(addr, resp)) {
    sendJsonError(422, "Sensor read failed");
    return;
  }

  JsonDocument doc;
  doc["value"] = resp.value;
  sendJson(doc);
}
