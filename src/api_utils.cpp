/**
 * DripDrop - Shared API Utilities Implementation
 */

#include "api_utils.h"
#include "config.h"
#include "relays.h"
#include "scenarios.h"
#include <WiFi.h>
#include <time.h>

void sendJson(const JsonDocument& doc, int code) {
#if DRIPDROP_DIAGNOSTICS
  const uint32_t started = micros();
#endif
  String body;
  const size_t expected = measureJson(doc);
  if (doc.overflowed() || !body.reserve(expected) || serializeJson(doc, body) != expected ||
      body.length() != expected) {
    server.send(503, "application/json", R"({"error":"Insufficient memory"})");
    return;
  }
#if DRIPDROP_DIAGNOSTICS
  Runtime.maxJsonUs = max(Runtime.maxJsonUs, uint32_t(micros() - started));
  const uint32_t sending = millis();
#endif
  server.send(code, "application/json", body);
#if DRIPDROP_DIAGNOSTICS
  Runtime.maxJsonSendMs = max(Runtime.maxJsonSendMs, uint32_t(millis() - sending));
#endif
}

bool commitSettings(const JsonDocument& doc) {
  switch (Settings.commit(doc)) {
    case DeviceSettings::Result::Saved: return true;
    case DeviceSettings::Result::Unchanged: sendJsonResponse(200, "ok"); break;
    case DeviceSettings::Result::Invalid: sendJsonError(400, "Invalid settings"); break;
    case DeviceSettings::Result::Failed: sendJsonError(500, "Cannot save settings"); break;
  }
  return false;
}

bool flushScenarios() {
  if (Scenarios.flush()) return true;
  sendJsonError(500, "Cannot save scenarios");
  return false;
}

void sendJsonResponse(int code, const char* message) {
  JsonDocument doc;
  doc["message"] = message;

  sendJson(doc, code);
}

void sendJsonError(int code, const char* error) {
  JsonDocument doc;
  doc["error"] = error;

  sendJson(doc, code);
}

void sendCorsHeaders() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Access-Control-Allow-Headers", "Content-Type, X-API-Key");
  server.sendHeader("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS");
  server.sendHeader("Access-Control-Max-Age", "600");
}

bool parseJsonBody(JsonDocument& doc, size_t maxLen) {
  const String* body = server.jsonBody();
  if (!body) {
    DEBUG_API("No request body\n");
    sendJsonError(400, "Missing request body");
    return false;
  }

  // Reject oversized bodies before parsing: ArduinoJson's pool grows to fit
  // whatever it is given, and the parsed copy is larger than the text.
  if (body->length() > maxLen) {
    DEBUG_API("Request body too large (%u bytes)\n", (unsigned)body->length());
    sendJsonError(413, "Request body too large");
    return false;
  }

  DeserializationError error = deserializeJson(doc, body->c_str(), body->length());
  if (error) {
    DEBUG_API("JSON parse error: %s\n", error.c_str());
    if (error == DeserializationError::NoMemory) sendJsonError(503, "Insufficient memory");
    else sendJsonError(400, "Invalid JSON");
    return false;
  }

  return true;
}

bool checkApiAuth() {
#if API_AUTH_ENABLED
  if (!server.hasHeader(API_KEY_HEADER)) {
    sendCorsHeaders();
    sendJsonError(401, "Missing API key");
    return false;
  }

  if (server.header(API_KEY_HEADER) != API_KEY) {
    sendCorsHeaders();
    sendJsonError(403, "Invalid API key");
    return false;
  }
#endif

  return true;
}

bool pathRelayId(uint8_t& relayId) {
  long id = server.pathArg(0).toInt();
  if (id < 1 || id > NUM_RELAYS) {
    sendJsonError(404, "Relay not found");
    return false;
  }
  relayId = static_cast<uint8_t>(id);
  return true;
}

bool isApiAuthorized() {
#if API_AUTH_ENABLED
  return server.hasHeader(API_KEY_HEADER) && server.header(API_KEY_HEADER) == API_KEY;
#else
  return true;
#endif
}

SystemStatus getSystemStatus() {
  SystemStatus status;
  status.uptime = millis();
  status.freeHeap = ESP.getFreeHeap();
  status.wifiConnected = (WiFi.status() == WL_CONNECTED);
  status.wifiRssi = WiFi.RSSI();
  status.apMode = Runtime.apMode;
  status.ntpSynced = Runtime.ntpSynced.load();
  status.currentTime = time(nullptr);
  status.activeRelays = Relays.getActiveCount();
  status.activeScenarios = Scenarios.count();
  return status;
}
