#pragma once
#include "Arduino.h"

constexpr int ESP_OK = 0;
using portMUX_TYPE = int;
constexpr int portMUX_INITIALIZER_UNLOCKED = 0;
inline void portENTER_CRITICAL(int*) {}
inline void portEXIT_CRITICAL(int*) {}

struct esp_timer_create_args_t {
  void (*callback)(void*);
  void* arg;
  const char* name;
};
struct TestAlarm {
  esp_timer_create_args_t args;
  int64_t deadline;
};
using esp_timer_handle_t = TestAlarm*;
inline TestAlarm* stubAlarms() { static TestAlarm alarms[4] = {}; return alarms; }
inline bool& stubAlarmFailure() { static bool fail = false; return fail; }
inline int64_t esp_timer_get_time() { return int64_t(millis()) * 1000; }
inline int esp_timer_create(const esp_timer_create_args_t* args, esp_timer_handle_t* handle) {
  static size_t count = 0;
  if (count == 4) return -1;
  *handle = &stubAlarms()[count++];
  (*handle)->args = *args;
  return ESP_OK;
}
inline int esp_timer_stop(esp_timer_handle_t h) { h->deadline = 0; return ESP_OK; }
inline int esp_timer_start_once(esp_timer_handle_t h, int64_t delayUs) {
  if (stubAlarmFailure()) return -1;
  h->deadline = esp_timer_get_time() + delayUs;
  return ESP_OK;
}
inline void fireAlarm(size_t index) {
  TestAlarm& alarm = stubAlarms()[index];
  if (alarm.deadline && esp_timer_get_time() >= alarm.deadline) {
    alarm.deadline = 0;
    alarm.args.callback(alarm.args.arg);
  }
}
