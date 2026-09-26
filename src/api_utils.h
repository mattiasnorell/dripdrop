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
#include <atomic>
#include "types.h"
#include "config.h"

// Global WebServer instance (defined in dripdrop.cpp)
extern WebServer server;

// Global state shared between dripdrop.cpp and handler files
extern bool apMode;
extern std::atomic<bool> ntpSynced;
extern unsigned long lastNtpSync;
extern String deviceName;
extern String wifiSsid;
extern String wifiPassword;

// Settings persistence (implemented in dripdrop.cpp)
void saveSettings();

// Shared HTTP utility functions (implemented in api_utils.cpp)
void sendJsonResponse(int code, const char* message);
void sendJsonError(int code, const char* error);
void sendCorsHeaders();
// Parses the request body into doc. On failure it sends the error response
// itself (400 missing/invalid, 413 too large) and returns false.
bool parseJsonBody(JsonDocument& doc, size_t maxLen = MAX_JSON_BODY_LEN);
bool checkApiAuth();
// Same check without sending a response — for upload callbacks, which run once
// per chunk; the request's completion handler reports the auth error once.
bool isApiAuthorized();
SystemStatus getSystemStatus();

// Shared LittleFS helpers (implemented in handlers_fs.cpp)
void mkdirRecursive(const String& path);
void removeDirRecursive(const String& dirPath);
