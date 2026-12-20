#include <unity.h>
#include <LittleFS.h>
#include <Update.h>
#include "api_utils.h"
#include "modules.h"
#include "relays.h"
#include "scenarios.h"
#include "timers.h"

#include "routes.h"

void setUp() {
  LittleFS.stub_reset();
  Settings = DeviceSettings();
  Scenarios.begin();
  Relays.begin();
  Timers.begin();
  Timers.setManualMaxOnSec(DEFAULT_MANUAL_MAX_ON_SEC);
  ESP.restarted = false;
  stubMillis() = 0;
  Update = UpdateStub();
  server.request(nullptr);
}

void tearDown() {}

void test_export_flushes_pending_changes_and_omits_credentials() {
  LittleFS.stub_write(SETTINGS_FILE, R"({"wifiPassword":"secret","mqttPassword":"test","name":"garden"})");
  JsonDocument doc;
  deserializeJson(doc, R"({"name":"morning","isActive":true,
    "conditions":[{"type":"time","hour":7,"minute":0}],
    "actions":[{"type":"relay","relayId":1,"state":"off"}]})");
  String id;
  TEST_ASSERT_NULL(Scenarios.add(doc.as<JsonObject>(), id));
  handleConfigExport();
  TEST_ASSERT_EQUAL(200, server.code);
  TEST_ASSERT_FALSE(deserializeJson(doc, server.response));
  TEST_ASSERT_TRUE(doc["settings"]["wifiPassword"].isUnbound());
  TEST_ASSERT_TRUE(doc["settings"]["mqttPassword"].isUnbound());
  TEST_ASSERT_EQUAL_STRING("morning", doc["scenarios"][0]["name"].as<const char*>());
  std::string bundle = server.response;
  server.request(bundle.c_str());
  handleConfigImport();
  TEST_ASSERT_EQUAL(200, server.code);
  TEST_ASSERT_TRUE(ESP.restarted);
}

void test_import_failure_does_not_reboot() {
  server.request(R"({"settings":{"name":"garden"}})");
  LittleFS.stub_setTruncateOnClose(true);
  handleConfigImport();
  TEST_ASSERT_EQUAL(500, server.code);
  TEST_ASSERT_FALSE(ESP.restarted);
  server.request(std::string(MAX_CONFIG_IMPORT_BODY_LEN + 1, 'x').c_str());
  handleConfigImport();
  TEST_ASSERT_EQUAL(413, server.code);
  TEST_ASSERT_FALSE(ESP.restarted);
}

void test_failed_failsafe_setting_is_not_applied() {
  server.request(R"({"manualMaxOnSeconds":0})");
  LittleFS.stub_setTruncateOnClose(true);
  handleRelaySettingsPost();
  TEST_ASSERT_EQUAL(500, server.code);
  TEST_ASSERT_EQUAL(DEFAULT_MANUAL_MAX_ON_SEC, Timers.getManualMaxOnSec());
}

void test_timer_remaining_and_projected_end_time() {
  Timers.start(1, 2);
  stubMillis() = 1100;
  time_t now = time(nullptr);
  handleTimerGet();
  JsonDocument result;
  TEST_ASSERT_FALSE(deserializeJson(result, server.response));
  TEST_ASSERT_EQUAL(1, result[0]["remaining"].as<int>());
  TEST_ASSERT_TRUE(result[0]["endTime"].as<time_t>() >= now + 1);
  TEST_ASSERT_EQUAL(-1, result[1]["endTime"].as<int>());
}

void test_ota_rejected_while_watering_and_timers_still_run() {
  for (auto upload : {handleOtaUpload, handleOtaFsUpload}) {
    Timers.start(1, 1);
    server.file.status = UPLOAD_FILE_START;
    upload();
    stubMillis() += 1000;
    server.file.status = UPLOAD_FILE_WRITE;
    upload();
    handleOtaUploadComplete();
    TEST_ASSERT_EQUAL(409, server.code);
    TEST_ASSERT_FALSE(Relays.getState(0));
    TEST_ASSERT_EQUAL(0, Update.attempts);
    TEST_ASSERT_FALSE(ESP.restarted);
  }
}

void test_scan_checks_timer_during_probes() {
  // Each simulated yield advances the clock by 1 ms.
  Timers.start(1, 1);
  stubMillis() = 950;
  handleModuleScan();
  TEST_ASSERT_EQUAL(200, server.code);
  TEST_ASSERT_EQUAL_STRING("[]", server.response.c_str());
  TEST_ASSERT_FALSE(Relays.getState(0));
}

void test_settings_snapshot_matches_sections_and_omits_secrets() {
  Settings.wifiPassword = "secret-wifi";
  Settings.mqttPassword = "secret-mqtt";
  Settings.name = "garden";
  Runtime.apMode = false;
  handleSystemSettings();
  TEST_ASSERT_EQUAL(200, server.code);
  TEST_ASSERT_TRUE(server.response.find("secret") == std::string::npos);
  JsonDocument snapshot;
  TEST_ASSERT_FALSE(deserializeJson(snapshot, server.response));
  TEST_ASSERT_EQUAL(4, snapshot.size());
  TEST_ASSERT_EQUAL_STRING("garden", snapshot["device"]["name"].as<const char*>());
  const struct { const char* key; void (*get)(); } sections[] = {
    {"device", handleSystemNameGet}, {"relays", handleRelaySettingsGet},
    {"mqtt", handleSystemMqttGet}, {"wifi", handleSystemWifiGet}
  };
  for (auto section : sections) {
    section.get();
    String expected;
    serializeJson(snapshot[section.key], expected);
    TEST_ASSERT_EQUAL_STRING(expected.c_str(), server.response.c_str());
  }
  Runtime.apMode = true;
  handleSystemSettings();
  Runtime.apMode = false;
  TEST_ASSERT_FALSE(deserializeJson(snapshot, server.response));
  TEST_ASSERT_TRUE(snapshot["wifi"]["ssid"].isNull());
  TEST_ASSERT_TRUE(snapshot["wifi"]["apMode"].as<bool>());
  TEST_ASSERT_FALSE(snapshot["wifi"]["connected"].as<bool>());
}

void test_readings_skip_drivers_and_isolate_failures() {
  Wire.stub_reset();
  Modules.begin();
  handleModuleReadings();
  TEST_ASSERT_EQUAL_STRING("[]", server.response.c_str());
  LittleFS.stub_write(MODULES_FILE, R"([{"uid":"bad","addr":8},{"uid":"motor","role":1,"addr":9},{"uid":"ok","addr":10}])");
  Modules.begin();
  SensorResponse good = {0, 12.5f};
  Wire.stub_setResponse(10, CMD_GET_READING, (uint8_t*)&good, sizeof(good));
  handleModuleReadings();
  TEST_ASSERT_EQUAL(200, server.code);
  JsonDocument readings;
  TEST_ASSERT_FALSE(deserializeJson(readings, server.response));
  TEST_ASSERT_EQUAL(2, readings.size());
  TEST_ASSERT_EQUAL_STRING("bad", readings[0]["uid"].as<const char*>());
  TEST_ASSERT_TRUE(readings[0]["value"].isNull());
  TEST_ASSERT_EQUAL_STRING("ok", readings[1]["uid"].as<const char*>());
  TEST_ASSERT_TRUE(readings[1]["value"].as<float>() == 12.5f);
  Wire.stub_reset();
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_settings_snapshot_matches_sections_and_omits_secrets);
  RUN_TEST(test_readings_skip_drivers_and_isolate_failures);
  RUN_TEST(test_scan_checks_timer_during_probes);
  RUN_TEST(test_export_flushes_pending_changes_and_omits_credentials);
  RUN_TEST(test_import_failure_does_not_reboot);
  RUN_TEST(test_failed_failsafe_setting_is_not_applied);
  RUN_TEST(test_timer_remaining_and_projected_end_time);
  RUN_TEST(test_ota_rejected_while_watering_and_timers_still_run);
  return UNITY_END();
}
