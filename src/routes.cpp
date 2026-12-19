/**
 * DripDrop - HTTP Route Registration
 *
 * Wires every URL to its handler on the global WebServer. The handler bodies
 * live in the handlers_*.cpp files; this file only owns the routing table.
 */

#include "api_utils.h"      // brings in <WebServer.h> + extern WebServer server
#include <uri/UriBraces.h>  // path-parameter patterns, e.g. UriBraces("/api/v1/relays/{}")
#include "routes.h"

// Every API endpoint lives under this versioned prefix. API "/relays" expands
// (via string-literal concatenation) to "/api/v1/relays".
#define API "/api/v1"

// =============================================================================
// Forward Declarations — HTTP Handlers (defined in handlers_*.cpp)
// =============================================================================

void handleRoot();
void handleStaticFile();
void handleFsInfo();
void handleFsList();
void handleFsDirDelete();
void handleFsUploadComplete();
void handleFsUpload();
void handleOtaUploadComplete();
void handleOtaUpload();
void handleOtaFsUploadComplete();
void handleOtaFsUpload();
void handleSystemStatus();
void handleSystemIp();
void handleSystemPing();
void handleSystemTime();
void handleSystemTimePost();
void handleSystemReboot();
void handleSystemNameGet();
void handleSystemNamePost();
void handleSystemMqttGet();
void handleSystemMqttPost();
void handleSystemWifiGet();
void handleSystemWifiPost();
void handleSystemUpdate();
void handleRelayList();
void handleRelayState();
void handleRelayUpdate();
void handleRelayOn();
void handleRelayOff();
void handleRelaysAllOff();
void handleRelaySettingsGet();
void handleRelaySettingsPost();
void handleTimerGet();
void handleTimerPost();
void handleTimerAbort();
void handleScenarioList();
void handleScenarioAdd();
void handleScenarioUpdate();
void handleScenarioDelete();
void handleScenarioRun();
void handleModuleList();
void handleModuleScan();
void handleModuleRegister();
void handleModuleUpdate();
void handleModuleRemove();
void handleModuleReading();
void handleModuleCommand();
void handleConfigExport();
void handleConfigImport();

// =============================================================================
// Route helpers
// =============================================================================

using Handler = void (*)();

// API endpoint: CORS headers and the API key check run before the handler, so
// no handler can forget either.
static void api(const Uri& uri, HTTPMethod method, Handler handler) {
  server.on(uri, method, [handler]() {
    sendCorsHeaders();
    if (!checkApiAuth()) return;
    handler();
  });
}

// Upload endpoint: `upload` runs once per chunk and checks the key itself
// (isApiAuthorized()); `complete` runs once at the end and reports errors.
static void api(const Uri& uri, HTTPMethod method, Handler complete, Handler upload) {
  server.on(uri, method, [complete]() {
    sendCorsHeaders();
    if (!checkApiAuth()) return;
    complete();
  }, upload);
}

// Public endpoint: CORS headers only, no API key.
static void publicApi(const Uri& uri, HTTPMethod method, Handler handler) {
  server.on(uri, method, [handler]() {
    sendCorsHeaders();
    handler();
  });
}

// =============================================================================
// HTTP Route Setup
// =============================================================================

void setupRoutes() {
  server.on("/", HTTP_GET, handleRoot);

  // System
  api(API "/system/status", HTTP_GET, handleSystemStatus);
  publicApi(API "/system/ip", HTTP_GET, handleSystemIp);
  publicApi(API "/system/ping", HTTP_GET, handleSystemPing);
  publicApi(API "/system/time", HTTP_GET, handleSystemTime);
  api(API "/system/time", HTTP_POST, handleSystemTimePost);
  api(API "/system/reboot", HTTP_POST, handleSystemReboot);
  api(API "/system/name", HTTP_GET, handleSystemNameGet);
  api(API "/system/name", HTTP_POST, handleSystemNamePost);
  api(API "/system/mqtt", HTTP_GET, handleSystemMqttGet);
  api(API "/system/mqtt", HTTP_POST, handleSystemMqttPost);
  api(API "/system/wifi", HTTP_GET, handleSystemWifiGet);
  api(API "/system/wifi", HTTP_POST, handleSystemWifiPost);
  api(API "/system/update", HTTP_POST, handleSystemUpdate);
  api(API "/system/relays", HTTP_GET, handleRelaySettingsGet);
  api(API "/system/relays", HTTP_POST, handleRelaySettingsPost);

  // Relays
  api(API "/relays", HTTP_GET, handleRelayList);
  api(API "/relays/off", HTTP_POST, handleRelaysAllOff);
  api(UriBraces(API "/relays/{}/state"), HTTP_GET, handleRelayState);
  api(UriBraces(API "/relays/{}"), HTTP_POST, handleRelayUpdate);
  api(UriBraces(API "/relays/{}/on"), HTTP_POST, handleRelayOn);
  api(UriBraces(API "/relays/{}/off"), HTTP_POST, handleRelayOff);

  // Timers
  api(API "/timers", HTTP_GET, handleTimerGet);
  api(UriBraces(API "/relays/{}/timer"), HTTP_POST, handleTimerPost);
  api(UriBraces(API "/relays/{}/timer"), HTTP_DELETE, handleTimerAbort);

  // Scenarios — register /scenarios/{}/run before /scenarios/{} (longer pattern first)
  api(API "/scenarios", HTTP_GET, handleScenarioList);
  api(API "/scenarios", HTTP_POST, handleScenarioAdd);
  api(UriBraces(API "/scenarios/{}/run"), HTTP_POST, handleScenarioRun);
  api(UriBraces(API "/scenarios/{}"), HTTP_POST, handleScenarioUpdate);
  api(UriBraces(API "/scenarios/{}"), HTTP_DELETE, handleScenarioDelete);

  // Modules — register /modules/{}/register before /modules/{} so the longer
  // pattern is tested first by the router
  api(API "/modules", HTTP_GET, handleModuleList);
  api(API "/modules/scan", HTTP_POST, handleModuleScan);
  api(UriBraces(API "/modules/{}/register"), HTTP_POST, handleModuleRegister);
  api(UriBraces(API "/modules/{}/reading"), HTTP_GET, handleModuleReading);
  api(UriBraces(API "/modules/{}/command"), HTTP_POST, handleModuleCommand);
  api(UriBraces(API "/modules/{}"), HTTP_POST, handleModuleUpdate);
  api(UriBraces(API "/modules/{}"), HTTP_DELETE, handleModuleRemove);

  // Config backup/restore
  api(API "/config/export", HTTP_GET,  handleConfigExport);
  api(API "/config/import", HTTP_POST, handleConfigImport);

  // Filesystem inspection
  api(API "/fs/info", HTTP_GET, handleFsInfo);
  api(API "/fs/list", HTTP_GET, handleFsList);
  // Filesystem: clear a directory (used by make ota-webapp before re-upload)
  api(API "/fs/dir", HTTP_DELETE, handleFsDirDelete);
  // Filesystem: upload a single file (used by make ota-webapp)
  api(API "/fs/upload", HTTP_POST, handleFsUploadComplete, handleFsUpload);

  // OTA updates (used by make ota-firmware / ota-fs)
  api(API "/ota/upload",    HTTP_POST, handleOtaUploadComplete,   handleOtaUpload);
  api(API "/ota/upload-fs", HTTP_POST, handleOtaFsUploadComplete, handleOtaFsUpload);

  // Static file serving + SPA fallback (registered last)
  server.onNotFound(handleStaticFile);
}
