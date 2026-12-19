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
  uint32_t now = millis();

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

  sendJson(doc);
}

void handleRelayState() {
  uint8_t relayId;
  if (!pathRelayId(relayId)) return;
  int8_t index = Relays.findByRelayId(relayId);

  const Relay* relay = Relays.getRelay(index);
  uint32_t now = millis();

  JsonDocument doc;
  doc["relayId"] = relayId;
  doc["customName"] = relay->customName[0] ? (const char*)relay->customName : (const char*)nullptr;
  doc["isOn"] = relay->isOn;
  doc["source"] = static_cast<int>(relay->source);

  if (Timers.isActive(relayId, now)) {
    doc["timerRemaining"] = Timers.getRemainingSeconds(relayId, now);
  }

  sendJson(doc);
}

void handleRelayUpdate() {
  uint8_t relayId;
  if (!pathRelayId(relayId)) return;
  int8_t index = Relays.findByRelayId(relayId);

  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  JsonVariantConst name = doc["customName"];
  if (name.isUnbound() || (!name.isNull() && !name.is<const char*>()) ||
      strlen(name | "") > 31) {
    sendJsonError(400, "Invalid relay name");
    return;
  }
  if (!Relays.setCustomName(index, name | "")) {
    sendJsonError(500, "Cannot save relay name");
    return;
  }
  sendJsonResponse(200, "Relay updated");
}

void handleRelayOn() {
  uint8_t relayId;
  if (!pathRelayId(relayId)) return;

  if (!Timers.manualOn(relayId)) {
    sendJsonError(500, "Cannot arm manual failsafe");
    return;
  }
  Mqtt.publishRelayEvent(LogEvent::RELAY_ON, relayId);
  sendJsonResponse(200, "ok");
}

void handleRelayOff() {
  uint8_t relayId;
  if (!pathRelayId(relayId)) return;
  Timers.off(relayId);
  Mqtt.publishRelayEvent(LogEvent::RELAY_OFF, relayId);
  sendJsonResponse(200, "ok");
}

// GET /system/relays — relay-wide settings
void handleRelaySettingsGet() {
  JsonDocument doc;
  doc["manualMaxOnSeconds"] = Timers.getManualMaxOnSec();

  sendJson(doc);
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
  JsonDocument next;
  Settings.encode(next);
  next["manualMaxOnSec"] = v;
  if (!commitSettings(next)) return;
  Timers.setManualMaxOnSec(Settings.manualMaxOnSec);
  sendJsonResponse(200, "ok");
}

void handleRelaysAllOff() {
  Timers.allOff();
  Mqtt.publishEvent(LogLevel::INFO, LogEvent::RELAYS_ALL_OFF);
  sendJsonResponse(200, "ok");
}
