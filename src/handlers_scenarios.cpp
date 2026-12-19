/**
 * DripDrop - Scenario HTTP Handlers
 *
 * Handles: /scenarios (GET + POST), /scenarios/{id} (POST + DELETE), /scenarios/{id}/run (POST)
 */

#include "api_utils.h"
#include "scenarios.h"
#include "mqtt.h"
#include <time.h>

void handleScenarioList() {
  // Streamed as chunks, one scenario at a time, so the whole list (up to
  // SCENARIOS_MAX_JSON_BYTES) is never built in RAM at once.
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  server.sendContent("[");
  bool first = true;
  Scenarios.serializeEach([&first](const String& json) {
    if (!first) server.sendContent(",");
    first = false;
    server.sendContent(json);
  });
  server.sendContent("]");
  server.sendContent("");  // terminating chunk
}

void handleScenarioAdd() {
  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  JsonObject input = doc.as<JsonObject>();
  String newId;
  const char* err = Scenarios.add(input, newId);

  if (err) {
    sendJsonError(400, err);
    return;
  }

  JsonDocument d;
  d["id"] = newId;
  d["name"] = input["name"];
  Mqtt.publishEventJson(LogLevel::INFO, LogEvent::SCENARIO_ADD, d.as<JsonVariantConst>());

  JsonDocument response;
  response["message"] = "ok";
  response["id"] = newId;

  String output;
  serializeJson(response, output);
  server.send(200, "application/json", output);
}

void handleScenarioUpdate() {
  String id = server.pathArg(0);

  JsonDocument doc;
  if (!parseJsonBody(doc)) return;

  JsonObject input = doc.as<JsonObject>();
  const char* err = Scenarios.update(id.c_str(), input);

  if (err) {
    sendJsonError(400, err);
    return;
  }

  JsonDocument d;
  d["id"] = id;
  d["name"] = input["name"];
  Mqtt.publishEventJson(LogLevel::INFO, LogEvent::SCENARIO_UPDATE, d.as<JsonVariantConst>());
  sendJsonResponse(200, "ok");
}

void handleScenarioDelete() {
  String id = server.pathArg(0);

  if (!Scenarios.remove(id.c_str())) {
    sendJsonError(404, "Scenario not found");
    return;
  }

  JsonDocument d;
  d["id"] = id;
  Mqtt.publishEventJson(LogLevel::INFO, LogEvent::SCENARIO_DELETE, d.as<JsonVariantConst>());
  sendJsonResponse(200, "ok");
}

void handleScenarioRun() {
  String id = server.pathArg(0);

  if (!Scenarios.run(id.c_str(), time(nullptr))) {
    sendJsonError(404, "Scenario not found");
    return;
  }

  sendJsonResponse(200, "ok");
}
