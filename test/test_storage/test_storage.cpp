/**
 * Unit tests for crash-safe file persistence (storage.cpp).
 */
#include <unity.h>
#include <LittleFS.h>
#include "storage.h"
#include "settings.h"
#include "config_import.h"
#include "scenarios.h"
#include "relays.h"
#include <string>
#include <ArduinoJson.h>

static const char* PATH = "/settings.json";
static const char* TMP = "/settings.json.tmp";

static void writeName(const char* name) {
  JsonDocument doc;
  doc["name"] = name;
  writeJsonAtomic(PATH, doc.as<JsonVariantConst>());
}

void setUp(void) {
  LittleFS.stub_reset();
  Settings = DeviceSettings();
  Scenarios.begin();
  Relays.begin();
}
void tearDown(void) {}

void test_write_creates_file_without_tmp(void) {
  JsonDocument doc;
  doc["name"] = "garden";
  TEST_ASSERT_TRUE(writeJsonAtomic(PATH, doc.as<JsonVariantConst>()));
  TEST_ASSERT_EQUAL_STRING("{\"name\":\"garden\"}", LittleFS.stub_read(PATH).c_str());
  TEST_ASSERT_FALSE(LittleFS.exists(TMP));
}

void test_write_replaces_existing_file(void) {
  writeName("old");
  writeName("new");
  TEST_ASSERT_EQUAL_STRING("{\"name\":\"new\"}", LittleFS.stub_read(PATH).c_str());
}

void test_error_at_close_keeps_old_file(void) {
  writeName("old");
  LittleFS.stub_setTruncateOnClose(true);
  JsonDocument doc;
  doc["name"] = "new";
  TEST_ASSERT_FALSE(writeJsonAtomic(PATH, doc.as<JsonVariantConst>()));
  TEST_ASSERT_EQUAL_STRING("{\"name\":\"old\"}", LittleFS.stub_read(PATH).c_str());
  TEST_ASSERT_FALSE(LittleFS.exists(TMP));
}

void test_writer_error_keeps_old_file(void) {
  writeName("old");
  TEST_ASSERT_FALSE(writeFileAtomic(PATH, [](File&) -> size_t { return 0; }));
  TEST_ASSERT_EQUAL_STRING("{\"name\":\"old\"}", LittleFS.stub_read(PATH).c_str());
  TEST_ASSERT_FALSE(LittleFS.exists(TMP));
}

void test_restore_tmp_when_original_missing(void) {
  LittleFS.stub_write(TMP, "{\"name\":\"new\"}");
  restoreInterruptedWrite(PATH);
  TEST_ASSERT_EQUAL_STRING("{\"name\":\"new\"}", LittleFS.stub_read(PATH).c_str());
  TEST_ASSERT_FALSE(LittleFS.exists(TMP));
}

void test_restore_drops_tmp_next_to_original(void) {
  LittleFS.stub_write(PATH, "{\"name\":\"old\"}");
  LittleFS.stub_write(TMP, "{\"na");
  restoreInterruptedWrite(PATH);
  TEST_ASSERT_EQUAL_STRING("{\"name\":\"old\"}", LittleFS.stub_read(PATH).c_str());
  TEST_ASSERT_FALSE(LittleFS.exists(TMP));
}

void test_restore_without_tmp_is_noop(void) {
  LittleFS.stub_write(PATH, "{}");
  restoreInterruptedWrite(PATH);
  TEST_ASSERT_EQUAL_STRING("{}", LittleFS.stub_read(PATH).c_str());
}

void test_unfinished_first_write_is_not_committed() {
  LittleFS.stub_write("/settings.json.writing", "{\"name\":");
  LittleFS.stub_write(TMP, "{\"name\":");
  restoreInterruptedWrite(PATH);
  TEST_ASSERT_FALSE(LittleFS.exists(PATH));
  TEST_ASSERT_FALSE(LittleFS.exists(TMP));
  TEST_ASSERT_FALSE(LittleFS.exists("/settings.json.writing"));
}

void test_rename_failure_keeps_previous_settings() {
  writeName("old");
  Settings.load();
  stubFs().failRenameTo = PATH;
  JsonDocument next;
  Settings.encode(next);
  next["name"] = "new";
  TEST_ASSERT_TRUE(Settings.commit(next) == DeviceSettings::Result::Failed);
  TEST_ASSERT_EQUAL_STRING("old", Settings.name.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"name\":\"old\"}", LittleFS.stub_read(PATH).c_str());
}

void test_unchanged_settings_skip_flash() {
  JsonDocument next;
  Settings.encode(next);
  TEST_ASSERT_TRUE(Settings.commit(next) == DeviceSettings::Result::Unchanged);
  TEST_ASSERT_EQUAL(0, stubFs().writes);
  next["name"] = std::string(DEVICE_NAME_MAX_BYTES + 1, 'A');
  TEST_ASSERT_TRUE(Settings.commit(next) == DeviceSettings::Result::Invalid);
  TEST_ASSERT_EQUAL(0, stubFs().writes);
}

void test_invalid_bundle_rejected_before_writes() {
  JsonDocument doc;
  deserializeJson(doc, R"({"settings":{"name":"garden"},"scenarios":[{"id":"1"}]})");
  TEST_ASSERT_TRUE(importConfig(doc) == ImportResult::Invalid);
  deserializeJson(doc, R"({"settings":{"name":"garden"},"modules":[{"uid":"x","addr":255}]})");
  TEST_ASSERT_TRUE(importConfig(doc) == ImportResult::Invalid);
  deserializeJson(doc, R"({"relayNames":{"5":"x"}})");
  TEST_ASSERT_TRUE(importConfig(doc) == ImportResult::Invalid);
  TEST_ASSERT_EQUAL(0, stubFs().writes);
}

void test_import_staging_failure_keeps_originals() {
  writeName("old");
  stubFs().failRenameTo = "/import.scenarios";
  JsonDocument doc;
  deserializeJson(doc, R"({"settings":{"name":"garden"},"scenarios":[]})");
  TEST_ASSERT_TRUE(importConfig(doc) == ImportResult::Failed);
  TEST_ASSERT_FALSE(LittleFS.exists("/import.ready"));
  TEST_ASSERT_FALSE(LittleFS.exists("/import.settings"));
  TEST_ASSERT_EQUAL_STRING("{\"name\":\"old\"}", LittleFS.stub_read(PATH).c_str());
}

void test_import_resume_after_interrupted_commit() {
  writeName("old");
  stubFs().failRenameTo = SCENARIOS_FILE;
  JsonDocument doc;
  deserializeJson(doc, R"({"settings":{"name":"garden"},"scenarios":[]})");
  TEST_ASSERT_TRUE(importConfig(doc) == ImportResult::Failed);
  TEST_ASSERT_TRUE(LittleFS.exists("/import.ready"));
  stubFs().failRenameTo.clear();
  TEST_ASSERT_TRUE(recoverConfigImport());
  TEST_ASSERT_TRUE(recoverConfigImport());
  TEST_ASSERT_FALSE(LittleFS.exists("/import.ready"));
  TEST_ASSERT_EQUAL_STRING("[]", LittleFS.stub_read(SCENARIOS_FILE).c_str());
  Settings.load();
  TEST_ASSERT_EQUAL_STRING("garden", Settings.name.c_str());
}

void test_import_preserves_only_matching_credentials() {
  Settings.wifiSsid = "garden";
  Settings.wifiPassword = "secret";
  Settings.mqttServer = "broker";
  Settings.mqttPassword = "mqtt";
  JsonDocument doc;
  deserializeJson(doc, R"({"settings":{"wifiSsid":"garden","mqttServer":"other"}})");
  TEST_ASSERT_TRUE(importConfig(doc) == ImportResult::Saved);
  Settings.load();
  TEST_ASSERT_EQUAL_STRING("secret", Settings.wifiPassword.c_str());
  TEST_ASSERT_EQUAL_STRING("", Settings.mqttPassword.c_str());
}

void test_relay_name_save_failure_rolls_back() {
  TEST_ASSERT_TRUE(Relays.setCustomName(0, "Old"));
  TEST_ASSERT_TRUE(Relays.setCustomName(0, "Old"));
  TEST_ASSERT_EQUAL(1, stubFs().writes);
  LittleFS.stub_setTruncateOnClose(true);
  TEST_ASSERT_FALSE(Relays.setCustomName(0, "New"));
  TEST_ASSERT_EQUAL_STRING("Old", Relays.getRelay(0)->customName);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_unfinished_first_write_is_not_committed);
  RUN_TEST(test_rename_failure_keeps_previous_settings);
  RUN_TEST(test_unchanged_settings_skip_flash);
  RUN_TEST(test_invalid_bundle_rejected_before_writes);
  RUN_TEST(test_import_staging_failure_keeps_originals);
  RUN_TEST(test_import_resume_after_interrupted_commit);
  RUN_TEST(test_import_preserves_only_matching_credentials);
  RUN_TEST(test_relay_name_save_failure_rolls_back);
  RUN_TEST(test_write_creates_file_without_tmp);
  RUN_TEST(test_write_replaces_existing_file);
  RUN_TEST(test_error_at_close_keeps_old_file);
  RUN_TEST(test_writer_error_keeps_old_file);
  RUN_TEST(test_restore_tmp_when_original_missing);
  RUN_TEST(test_restore_drops_tmp_next_to_original);
  RUN_TEST(test_restore_without_tmp_is_noop);
  return UNITY_END();
}
