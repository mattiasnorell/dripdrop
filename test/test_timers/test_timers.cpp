/**
 * Unit tests for TimerManager.
 *
 * Tests start/abort/check lifecycle, duration validation, manual-control
 * override, and query methods (isActive, getRemainingSeconds, get).
 */
#include <unity.h>
#include <esp_timer.h>
#include <LittleFS.h>
#include "relays.h"
#include "timers.h"

// ---------------------------------------------------------------------------
// setUp / tearDown
// ---------------------------------------------------------------------------

void setUp(void) {
  stubMillis() = 0;
  stubAlarmFailure() = false;
  Relays.begin();
  Timers.begin();
}

void tearDown(void) {}

// ---------------------------------------------------------------------------
// start() tests
// ---------------------------------------------------------------------------

void test_start_valid(void) {
  bool ok = Timers.start(1, 600);  // relay 1, 10 minutes
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_TRUE(Relays.getState(0));  // relay index 0 is on

  Relay* v = Relays.getRelay(0);
  TEST_ASSERT_EQUAL(RelaySource::TIMER, v->source);
}

void test_start_invalid_relay_zero(void) {
  bool ok = Timers.start(0, 600);
  TEST_ASSERT_FALSE(ok);
}

void test_start_invalid_relay_too_high(void) {
  bool ok = Timers.start(NUM_RELAYS + 1, 600);
  TEST_ASSERT_FALSE(ok);
}

void test_start_duration_zero(void) {
  bool ok = Timers.start(1, 0);
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_FALSE(Relays.getState(0));
}

void test_start_duration_exceeds_max(void) {
  bool ok = Timers.start(1, MAX_TIMER_DURATION_SEC + 1);
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_FALSE(Relays.getState(0));
}

// ---------------------------------------------------------------------------
// check() tests
// ---------------------------------------------------------------------------

void test_check_active_timer_keeps_relay_on(void) {
  Timers.start(1, 600);
  uint32_t now = millis();

  // Check while timer is still active
  Timers.check(now + 300000U);
  TEST_ASSERT_TRUE(Relays.getState(0));
}

void test_check_active_timer_turns_relay_on_if_off(void) {
  Timers.start(1, 600);
  uint32_t now = millis();

  // Externally turn relay off (simulating something turning it off)
  Relays.setState(0, false, RelaySource::NONE);
  TEST_ASSERT_FALSE(Relays.getState(0));

  // check() should turn it back on
  Timers.check(now + 100000U);
  TEST_ASSERT_TRUE(Relays.getState(0));
}

void test_check_expired_timer_turns_relay_off(void) {
  Timers.start(1, 600);
  uint32_t now = millis();

  // Check after timer has expired
  Timers.check(now + 601000U);
  TEST_ASSERT_FALSE(Relays.getState(0));

  // Timer should now be inactive
  TEST_ASSERT_FALSE(Timers.isActive(1, now + 601000U));
}

void test_check_expired_timer_manual_override(void) {
  Timers.start(1, 600);
  uint32_t now = millis();

  // Switch relay to manual control
  Relays.setState(0, true, RelaySource::MANUAL);

  // Timer expires — relay should stay on because it's manually controlled
  Timers.check(now + 601000U);
  TEST_ASSERT_TRUE(Relays.getState(0));
  TEST_ASSERT_EQUAL(RelaySource::MANUAL, Relays.getRelay(0)->source);
}

void test_check_inactive_timer_no_change(void) {
  // No timer started — relay should remain off
  uint32_t now = millis();
  Timers.check(now);
  TEST_ASSERT_FALSE(Relays.getState(0));
}

void test_check_multiple_timers_one_expires(void) {
  uint32_t now = millis();
  Timers.start(1, 300);   // expires at now+300
  Timers.start(2, 600);   // expires at now+600

  // At now+400: timer 1 expired, timer 2 still active
  Timers.check(now + 400000U);
  TEST_ASSERT_FALSE(Relays.getState(0));  // relay 1 off
  TEST_ASSERT_TRUE(Relays.getState(1));   // relay 2 still on
}

// ---------------------------------------------------------------------------
// abort() tests
// ---------------------------------------------------------------------------

void test_abort_active_timer(void) {
  Timers.start(1, 600);
  TEST_ASSERT_TRUE(Relays.getState(0));

  bool ok = Timers.abort(1);
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_FALSE(Relays.getState(0));
}

void test_abort_inactive_timer(void) {
  // No timer started for relay 1
  bool ok = Timers.abort(1);
  TEST_ASSERT_FALSE(ok);
}

void test_abort_invalid_relay(void) {
  bool ok = Timers.abort(0);
  TEST_ASSERT_FALSE(ok);
}

void test_abort_manual_override(void) {
  Timers.start(1, 600);
  // Switch to manual control
  Relays.setState(0, true, RelaySource::MANUAL);

  bool ok = Timers.abort(1);
  TEST_ASSERT_TRUE(ok);
  // Relay should stay on because it's manually controlled
  TEST_ASSERT_TRUE(Relays.getState(0));
  TEST_ASSERT_EQUAL(RelaySource::MANUAL, Relays.getRelay(0)->source);
}

// ---------------------------------------------------------------------------
// abortAll() tests
// ---------------------------------------------------------------------------

void test_abort_all_multiple_active(void) {
  Timers.start(1, 600);
  Timers.start(2, 600);
  Timers.start(3, 600);

  Timers.abortAll();

  TEST_ASSERT_FALSE(Relays.getState(0));
  TEST_ASSERT_FALSE(Relays.getState(1));
  TEST_ASSERT_FALSE(Relays.getState(2));
}

void test_abort_all_none_active(void) {
  // Should not crash
  Timers.abortAll();
  TEST_ASSERT_FALSE(Relays.getState(0));
}

// ---------------------------------------------------------------------------
// isActive() / getRemainingSeconds() tests
// ---------------------------------------------------------------------------

void test_is_active_and_remaining(void) {
  Timers.start(1, 600);
  uint32_t now = millis();

  TEST_ASSERT_TRUE(Timers.isActive(1, now + 100000U));
  uint32_t remaining = Timers.getRemainingSeconds(1, now + 100000U);
  TEST_ASSERT_EQUAL_UINT32(500, remaining);
}

void test_is_active_expired(void) {
  Timers.start(1, 600);
  uint32_t now = millis();

  TEST_ASSERT_FALSE(Timers.isActive(1, now + 601000U));
  TEST_ASSERT_EQUAL_UINT32(0, Timers.getRemainingSeconds(1, now + 601000U));
}

void test_is_active_invalid_relay(void) {
  TEST_ASSERT_FALSE(Timers.isActive(0, millis()));
  TEST_ASSERT_EQUAL_UINT32(0, Timers.getRemainingSeconds(0, millis()));
}

// ---------------------------------------------------------------------------
// get() tests
// ---------------------------------------------------------------------------

void test_get_valid_index(void) {
  Timer* t = Timers.get(0);
  TEST_ASSERT_NOT_NULL(t);
  TEST_ASSERT_EQUAL(1, t->relayId);
}

void test_get_out_of_range(void) {
  Timer* t = Timers.get(NUM_RELAYS);
  TEST_ASSERT_NULL(t);
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Change notifications (MQTT relay state is published from Relays.onChange)
// ---------------------------------------------------------------------------

static int s_notified = 0;
static void countChange(uint8_t) { s_notified++; }

void test_abort_manual_override_still_notifies(void) {
  Timers.start(1, 600);
  Relays.setState(0, true, RelaySource::MANUAL);
  Relays.onChange(countChange);
  s_notified = 0;

  Timers.abort(1);  // relay stays on (manual) but its timer is gone
  TEST_ASSERT_EQUAL(1, s_notified);
  Relays.onChange(nullptr);
}

void test_expire_manual_override_still_notifies(void) {
  Timers.start(1, 600);
  Relays.setState(0, true, RelaySource::MANUAL);
  Relays.onChange(countChange);
  s_notified = 0;

  Timers.check(millis() + 601000U);
  TEST_ASSERT_EQUAL(1, s_notified);
  Relays.onChange(nullptr);
}

// ---------------------------------------------------------------------------
// manualOn() failsafe
// ---------------------------------------------------------------------------

void test_manual_on_with_limit_turns_off_after_limit(void) {
  Timers.setManualMaxOnSec(3600);
  uint32_t now = millis();
  TEST_ASSERT_TRUE(Timers.manualOn(1));
  TEST_ASSERT_TRUE(Relays.getState(0));
  TEST_ASSERT_EQUAL(RelaySource::MANUAL, Relays.getRelay(0)->source);
  TEST_ASSERT_TRUE(Timers.isActive(1, now));

  Timers.check(now + 3601000U);
  TEST_ASSERT_FALSE(Relays.getState(0));
}

void test_manual_on_without_limit_stays_on(void) {
  Timers.setManualMaxOnSec(0);
  uint32_t now = millis();
  TEST_ASSERT_TRUE(Timers.manualOn(1));
  TEST_ASSERT_FALSE(Timers.isActive(1, now));

  Timers.check(now + (MAX_TIMER_DURATION_SEC + 1) * 1000);
  TEST_ASSERT_TRUE(Relays.getState(0));
  Timers.setManualMaxOnSec(DEFAULT_MANUAL_MAX_ON_SEC);
}

void test_manual_on_replaces_user_timer(void) {
  Timers.setManualMaxOnSec(3600);
  uint32_t now = millis();
  Timers.start(1, 60);          // user timer
  Timers.manualOn(1);           // manual takes over, with its own failsafe

  Timers.check(now + 61000U);       // the user timer's end no longer applies
  TEST_ASSERT_TRUE(Relays.getState(0));
  Timers.check(now + 3601000U);
  TEST_ASSERT_FALSE(Relays.getState(0));
}

void test_abort_manual_failsafe_turns_off(void) {
  Timers.setManualMaxOnSec(3600);
  Timers.manualOn(1);
  TEST_ASSERT_TRUE(Timers.abort(1));
  TEST_ASSERT_FALSE(Relays.getState(0));
}

void test_unlimited_manual_on_clears_previous_failsafe() {
  Timers.setManualMaxOnSec(1);
  Timers.manualOn(1);
  Timers.setManualMaxOnSec(0);
  Timers.manualOn(1);
  Timers.check(1001);
  TEST_ASSERT_TRUE(Relays.getState(0));
  TEST_ASSERT_FALSE(Timers.isActive(1, 0));
  Timers.setManualMaxOnSec(DEFAULT_MANUAL_MAX_ON_SEC);
}

void test_manual_on_invalid_relay(void) {
  TEST_ASSERT_FALSE(Timers.manualOn(0));
  TEST_ASSERT_FALSE(Timers.manualOn(NUM_RELAYS + 1));
}

void test_monotonic_expiration_across_rollover() {
  stubMillis() = UINT32_MAX - 500;
  Timers.start(1, 1);
  stubMillis() += 999;
  Timers.check(millis());
  TEST_ASSERT_TRUE(Relays.getState(0));
  TEST_ASSERT_EQUAL(1, Timers.getRemainingSeconds(1, millis()));
  stubMillis()++;
  Timers.check(millis());
  TEST_ASSERT_FALSE(Relays.getState(0));
}

void test_gpio_cutoff_runs_during_loop_stall() {
  TEST_ASSERT_TRUE(Timers.start(1, 2));
  TEST_ASSERT_EQUAL(LOW, digitalRead(RELAY_PINS[0]));
  stubMillis() = 2000;
  fireAlarm(0);
  TEST_ASSERT_EQUAL(HIGH, digitalRead(RELAY_PINS[0]));
  Timers.check(millis());
  TEST_ASSERT_FALSE(Relays.getState(0));
}

void test_rearm_ignores_old_callback_and_restores_expired_output() {
  Timers.start(1, 1);
  auto pending = stubAlarms()[0].args;
  stubMillis() = 800;
  Timers.start(1, 3);
  stubMillis() = 1000;
  pending.callback(pending.arg);
  TEST_ASSERT_EQUAL(LOW, digitalRead(RELAY_PINS[0]));
  stubMillis() = 3800;
  fireAlarm(0);
  TEST_ASSERT_EQUAL(HIGH, digitalRead(RELAY_PINS[0]));
  Timers.start(1, 1);
  TEST_ASSERT_EQUAL(LOW, digitalRead(RELAY_PINS[0]));
  Timers.off(1);
  TEST_ASSERT_EQUAL(HIGH, digitalRead(RELAY_PINS[0]));
  TEST_ASSERT_EQUAL(0, stubAlarms()[0].deadline);
}

void test_alarm_failure_leaves_pin_off() {
  Timers.start(1, 2);
  stubAlarmFailure() = true;
  TEST_ASSERT_FALSE(Timers.start(1, 10));
  TEST_ASSERT_EQUAL(HIGH, digitalRead(RELAY_PINS[0]));
  TEST_ASSERT_FALSE(Timers.isActive(1, millis()));
  TEST_ASSERT_FALSE(Relays.getState(0));
}

void test_unlimited_override_cancels_hardware_deadline() {
  Timers.start(1, 1);
  auto pending = stubAlarms()[0].args;
  Timers.setManualMaxOnSec(0);
  Timers.manualOn(1);
  stubMillis() = 2000;
  pending.callback(pending.arg);
  TEST_ASSERT_EQUAL(LOW, digitalRead(RELAY_PINS[0]));
  TEST_ASSERT_EQUAL(0, stubAlarms()[0].deadline);
  Timers.off(1);
  Timers.setManualMaxOnSec(DEFAULT_MANUAL_MAX_ON_SEC);
}

int main(int argc, char** argv) {
  UNITY_BEGIN();
  RUN_TEST(test_gpio_cutoff_runs_during_loop_stall);
  RUN_TEST(test_rearm_ignores_old_callback_and_restores_expired_output);
  RUN_TEST(test_alarm_failure_leaves_pin_off);
  RUN_TEST(test_unlimited_override_cancels_hardware_deadline);
  RUN_TEST(test_monotonic_expiration_across_rollover);

  // start()
  RUN_TEST(test_start_valid);
  RUN_TEST(test_start_invalid_relay_zero);
  RUN_TEST(test_start_invalid_relay_too_high);
  RUN_TEST(test_start_duration_zero);
  RUN_TEST(test_start_duration_exceeds_max);

  // check()
  RUN_TEST(test_check_active_timer_keeps_relay_on);
  RUN_TEST(test_check_active_timer_turns_relay_on_if_off);
  RUN_TEST(test_check_expired_timer_turns_relay_off);
  RUN_TEST(test_check_expired_timer_manual_override);
  RUN_TEST(test_check_inactive_timer_no_change);
  RUN_TEST(test_check_multiple_timers_one_expires);

  // abort()
  RUN_TEST(test_abort_active_timer);
  RUN_TEST(test_abort_inactive_timer);
  RUN_TEST(test_abort_invalid_relay);
  RUN_TEST(test_abort_manual_override);
  RUN_TEST(test_abort_manual_override_still_notifies);
  RUN_TEST(test_expire_manual_override_still_notifies);
  RUN_TEST(test_manual_on_with_limit_turns_off_after_limit);
  RUN_TEST(test_manual_on_without_limit_stays_on);
  RUN_TEST(test_manual_on_replaces_user_timer);
  RUN_TEST(test_abort_manual_failsafe_turns_off);
  RUN_TEST(test_manual_on_invalid_relay);
  RUN_TEST(test_unlimited_manual_on_clears_previous_failsafe);

  // abortAll()
  RUN_TEST(test_abort_all_multiple_active);
  RUN_TEST(test_abort_all_none_active);

  // isActive() / getRemainingSeconds()
  RUN_TEST(test_is_active_and_remaining);
  RUN_TEST(test_is_active_expired);
  RUN_TEST(test_is_active_invalid_relay);

  // get()
  RUN_TEST(test_get_valid_index);
  RUN_TEST(test_get_out_of_range);

  return UNITY_END();
}
