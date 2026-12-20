/**
 * DripDrop - Shared API Utilities
 *
 * Declares the global WebServer instance and shared state that HTTP handler
 * files need, plus utility function prototypes used across all handlers.
 */

#pragma once

#include <Arduino.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include "types.h"
#include "config.h"

#include "settings.h"

// Core 2.x WebServer::arg returns a String by value. Borrow the body only
// during the handler to avoid a second allocation of up to 32 KiB.
class ApiServer : public WebServer {
public:
  using WebServer::WebServer;
#if DRIPDROP_DIAGNOSTICS
  // Arduino core 2.x sets _statusChange when it accepts the current client.
  uint32_t clientAgeMs() const { return millis() - _statusChange; }
#endif
  const String* jsonBody() const {
    for (int i = _currentArgCount - 1; i >= 0; --i)
      if (_currentArgs[i].key == "plain") return &_currentArgs[i].value;
    return nullptr;
  }
};
extern ApiServer server;

void sendJson(const JsonDocument& doc, int code = 200);
bool commitSettings(const JsonDocument& doc);
bool flushScenarios();

// Re-register mDNS under the hostname for the current deviceName
// (implemented in dripdrop.cpp)
void restartMdns();

// Shared HTTP utility functions (implemented in api_utils.cpp)
void sendJsonResponse(int code, const char* message);
void sendJsonError(int code, const char* error);
void sendCorsHeaders();
// Parses the request body into doc. On failure it sends the error response
// itself (400 missing/invalid, 413 too large) and returns false.
bool parseJsonBody(JsonDocument& doc, size_t maxLen = MAX_JSON_BODY_LEN);
bool checkApiAuth();
// Reads path argument 0 as a 1-based relay ID. On an unknown ID it sends 404
// itself and returns false. (Range-checked before narrowing, so "/relays/257"
// is not relay 1.)
bool pathRelayId(uint8_t& relayId);
// Same check without sending a response — for upload callbacks, which run once
// per chunk; the request's completion handler reports the auth error once.
bool isApiAuthorized();
SystemStatus getSystemStatus();

// Shared LittleFS helpers (implemented in handlers_fs.cpp)
void mkdirRecursive(const String& path);
void removeDirRecursive(const String& dirPath);
