/**
 * DripDrop - Timer HTTP Handlers
 *
 * Handles: /timers, /relays/{id}/timer (POST + DELETE)
 */

#include "api_utils.h"
#include "timers.h"
#include "relays.h"
#include "config.h"
#include <time.h>

void handleTimerGet() {
  time_t now = time(nullptr);

  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();

  for (uint8_t i = 0; i < NUM_RELAYS; i++) {
    const Timer* timer = Timers.get(i);
    if (!timer) continue;

    JsonObject obj = arr.add<JsonObject>();
    obj["relayId"] = timer->relayId;
    obj["endTime"] = timer->endTime;
    obj["active"] = timer->isActive(now);

    if (timer->isActive(now)) {
      obj["remaining"] = static_cast<long>(timer->endTime - now);
    }
  }

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleTimerPost() {
  uint8_t relayId;
  if (!pathRelayId(relayId)) return;

  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  if (!doc["duration"].is<int>()) {
    sendJsonError(400, "Missing duration");
    return;
  }

  uint32_t duration = doc["duration"];

  if (duration == 0 || duration > MAX_TIMER_DURATION_SEC) {
    char msg[64];
    snprintf(msg, sizeof(msg), "Duration must be 1-%lu seconds", (unsigned long)MAX_TIMER_DURATION_SEC);
    sendJsonError(400, msg);
    return;
  }

  if (!Timers.start(relayId, duration)) {
    sendJsonError(500, "Failed to start timer");
    return;
  }

  sendJsonResponse(200, "ok");
}

void handleTimerAbort() {
  uint8_t relayId;
  if (!pathRelayId(relayId)) return;

  Timers.abort(relayId);
  sendJsonResponse(200, "ok");
}
