#include <unity.h>
#include "DeviceDiscovery.h"
#include "settings.h"
#include "mqtt.h"
#include "relays.h"
#include "timers.h"

extern void (*stubJob)();
static void runWorker() {
  TEST_ASSERT_TRUE(stubJob != nullptr);
  auto job = stubJob;
  stubJob = nullptr;
  job();
}

void setUp() {
  broker() = BrokerStub();
  datagrams() = DatagramStub();
  Settings = DeviceSettings();
  Settings.mqttEnabled = true;
  Settings.mqttServer = "broker";
  Relays.begin();
  Timers.begin();
  Mqtt.begin();
  Mqtt.reconfigure();
}
void tearDown() {}

void test_discovery_polling_and_packet_drain() {
  DeviceDiscovery discovery;
  Settings.name = std::string(63, '"').c_str();
  discovery.begin();
  JsonDocument json;
  TEST_ASSERT_FALSE(deserializeJson(json, datagrams().outgoing));
  TEST_ASSERT_EQUAL_STRING(Settings.name.c_str(), json["name"].as<const char*>());
  datagrams().incoming.assign(300, 'x');
  for (uint32_t ms = 1; ms <= 1000; ++ms) discovery.handle(ms);
  TEST_ASSERT_EQUAL(20, datagrams().polls);
  TEST_ASSERT_TRUE(datagrams().incoming.empty());
  datagrams().outgoing.clear();
  datagrams().incoming = R"({"type":"DISCOVER"})";
  discovery.handle(1050);
  TEST_ASSERT_FALSE(datagrams().outgoing.empty());
}

void test_reconfigure_during_connect_discards_old_connection() {
  Mqtt.loop(0);
  Settings.name = "new";
  Mqtt.reconfigure();
  runWorker();
  TEST_ASSERT_FALSE(Mqtt.isConnected());
  Mqtt.loop(1);
  TEST_ASSERT_FALSE(broker().connected);
  TEST_ASSERT_EQUAL(0, broker().subscriptions);
  Mqtt.loop(2);
  runWorker();
  Mqtt.loop(3);
  TEST_ASSERT_TRUE(Mqtt.isConnected());
  TEST_ASSERT_EQUAL(2, broker().subscriptions);
  TEST_ASSERT_EQUAL_STRING("dripdrop/new/system/state", broker().topic.c_str());
}

void test_broker_failure_backs_off() {
  broker().accept = false;
  Mqtt.loop(0);
  runWorker();
  Mqtt.loop(1);
  Mqtt.loop(15000);
  TEST_ASSERT_TRUE(stubJob == nullptr);
  Mqtt.loop(15001);
  runWorker();
  Mqtt.loop(15002);
  TEST_ASSERT_FALSE(Mqtt.isConnected());
}

void test_mqtt_commands_and_escaped_sensor_payload() {
  Mqtt.loop(0);
  runWorker();
  Mqtt.loop(1);
  char topic[] = "dripdrop/dripdrop/relay/1/set";
  uint8_t on[] = "ON", off[] = "OFF";
  broker().callback(topic, on, 2);
  TEST_ASSERT_TRUE(Relays.getState(0));
  broker().callback(topic, off, 3);
  TEST_ASSERT_FALSE(Relays.getState(0));
  TEST_ASSERT_FALSE(Timers.isActive(1, millis()));
  Mqtt.publishSensorReading("123456789012", 1.25f, "tmp", "\"C");
  JsonDocument doc;
  TEST_ASSERT_FALSE(deserializeJson(doc, broker().payload));
  TEST_ASSERT_EQUAL_STRING("\"C", doc["unit"].as<const char*>());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_discovery_polling_and_packet_drain);
  RUN_TEST(test_reconfigure_during_connect_discards_old_connection);
  RUN_TEST(test_broker_failure_backs_off);
  RUN_TEST(test_mqtt_commands_and_escaped_sensor_payload);
  return UNITY_END();
}
