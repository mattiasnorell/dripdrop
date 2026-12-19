/**
 * DripDrop - Relay HTTP Handlers
 *
 * Handles: /relays, /relays/{id}/state, /relays/{id},
 *          /relays/{id}/on, /relays/{id}/off, /relays/off
 */

#include "api_utils.h"
#include "relays.h"
#include "timers.h"
#include "mqtt.h"
#include <time.h>

void handleRelayList() {
  time_t now = time(nullptr);

  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();

  for (uint8_t i = 0; i < Relays.count(); i++) {
    const Relay* relay = Relays.getRelay(i);
    if (!relay) continue;

    JsonObject obj = arr.add<JsonObject>();
    obj["id"] = relay->id;
    obj["customName"] = relay->customName[0] ? (const char*)relay->customName : (const char*)nullptr;
    obj["isOn"] = relay->isOn;
    obj["source"] = static_cast<int>(relay->source);
    obj["lastRunStart"] = relay->lastRunStart;
    obj["lastRunEnd"] = relay->lastRunEnd;

    if (Timers.isActive(relay->id, now)) {
      obj["timerRemaining"] = Timers.getRemainingSeconds(relay->id, now);
    }
  }

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleRelayState() {
  uint8_t relayId;
  if (!pathRelayId(relayId)) return;
  int8_t index = Relays.findByRelayId(relayId);

  const Relay* relay = Relays.getRelay(index);
  time_t now = time(nullptr);

  JsonDocument doc;
  doc["relayId"] = relayId;
  doc["customName"] = relay->customName[0] ? (const char*)relay->customName : (const char*)nullptr;
  doc["isOn"] = relay->isOn;
  doc["source"] = static_cast<int>(relay->source);

  if (Timers.isActive(relayId, now)) {
    doc["timerRemaining"] = Timers.getRemainingSeconds(relayId, now);
  }

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleRelayUpdate() {
  uint8_t relayId;
  if (!pathRelayId(relayId)) return;
  int8_t index = Relays.findByRelayId(relayId);

  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  if (doc["customName"].is<const char*>() || doc["customName"].isNull()) {
    if (doc["customName"].isNull() || doc["customName"].as<const char*>()[0] == '\0') {
      Relays.setCustomName(index, nullptr);
    } else {
      Relays.setCustomName(index, doc["customName"].as<const char*>());
    }
  }

  sendJsonResponse(200, "Relay updated");
}

void handleRelayOn() {
  uint8_t relayId;
  if (!pathRelayId(relayId)) return;

  Timers.manualOn(relayId);  // starts the failsafe auto-off if configured
  char d[32];
  snprintf(d, sizeof(d), "{\"relayId\":%d}", relayId);
  Mqtt.publishEvent(LogLevel::INFO, LogEvent::RELAY_ON, d);
  sendJsonResponse(200, "ok");
}

void handleRelayOff() {
  uint8_t relayId;
  if (!pathRelayId(relayId)) return;
  int8_t index = Relays.findByRelayId(relayId);

  Timers.abort(relayId);
  Relays.setState(index, false, RelaySource::NONE);
  char d[32];
  snprintf(d, sizeof(d), "{\"relayId\":%d}", relayId);
  Mqtt.publishEvent(LogLevel::INFO, LogEvent::RELAY_OFF, d);
  sendJsonResponse(200, "ok");
}

// GET /system/relays — relay-wide settings
void handleRelaySettingsGet() {
  JsonDocument doc;
  doc["manualMaxOnSeconds"] = Timers.getManualMaxOnSec();

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

// POST /system/relays — {"manualMaxOnSeconds": N}, 0 = no limit
void handleRelaySettingsPost() {
  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  JsonVariant v = doc["manualMaxOnSeconds"];
  if (!v.is<long>() || v.as<long>() < 0 || v.as<long>() > (long)MAX_TIMER_DURATION_SEC) {
    char msg[80];
    snprintf(msg, sizeof(msg), "manualMaxOnSeconds must be 0-%lu (0 = no limit)",
             (unsigned long)MAX_TIMER_DURATION_SEC);
    sendJsonError(400, msg);
    return;
  }

  // Applies to the next manual ON; relays already on keep their timers.
  Timers.setManualMaxOnSec(v.as<uint32_t>());
  saveSettings();
  sendJsonResponse(200, "ok");
}

void handleRelaysAllOff() {
  Timers.abortAll();
  Relays.allOff();
  Mqtt.publishEvent(LogLevel::INFO, LogEvent::RELAYS_ALL_OFF);
  sendJsonResponse(200, "ok");
}
