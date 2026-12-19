/**
 * Unit tests for crash-safe file persistence (storage.cpp).
 */
#include <unity.h>
#include <ArduinoJson.h>

#include "../stubs/stubs_common.cpp"
#include "../../src/storage.cpp"

static const char* PATH = "/settings.json";
static const char* TMP = "/settings.json.tmp";

static void writeName(const char* name) {
  JsonDocument doc;
  doc["name"] = name;
  writeJsonAtomic(PATH, doc.as<JsonVariantConst>());
}

void setUp(void) { LittleFS.stub_reset(); }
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

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_write_creates_file_without_tmp);
  RUN_TEST(test_write_replaces_existing_file);
  RUN_TEST(test_error_at_close_keeps_old_file);
  RUN_TEST(test_writer_error_keeps_old_file);
  RUN_TEST(test_restore_tmp_when_original_missing);
  RUN_TEST(test_restore_drops_tmp_next_to_original);
  RUN_TEST(test_restore_without_tmp_is_noop);
  return UNITY_END();
}
