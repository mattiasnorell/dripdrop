/**
 * DripDrop - HTTP Route Registration
 */

#pragma once

// Registers all HTTP routes on the global `server`. Call once from setup().
void setupRoutes();

// Implemented in handlers_*.cpp and exercised directly by native tests.
void handleRoot();
void handleStaticFile();
void handleFsInfo();
void handleFsList();
void handleFsDirDelete();
void handleFsUploadComplete();
void handleFsUpload();
void handleOtaUploadComplete();
void handleOtaUpload();
void handleOtaFsUpload();
void handleSystemStatus();
void handleSystemSettings();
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
void handleModuleReadings();
void handleModuleCommand();
void handleConfigExport();
void handleConfigImport();
