/**
 * DripDrop - Relay Controller Implementation
 */

#include "relays.h"
#include "storage.h"
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <esp_timer.h>

namespace {
// Only the GPIO and its deadline are shared with the ESP timer task.
// All relay metadata, callbacks, MQTT and filesystem work stay on loop().
struct Output {
  uint8_t pin;
  esp_timer_handle_t alarm;
  int64_t deadlineUs;
};
Output outputs[NUM_RELAYS] = {};
portMUX_TYPE outputLock = portMUX_INITIALIZER_UNLOCKED;

void drive(uint8_t pin, bool on) {
  digitalWrite(pin, on == RELAY_ACTIVE_HIGH ? HIGH : LOW);
}

void cutoff(void* arg) {
  Output& out = *static_cast<Output*>(arg);
  portENTER_CRITICAL(&outputLock);
  // A previous callback may already be queued when the relay is rearmed.
  if (out.deadlineUs && esp_timer_get_time() >= out.deadlineUs) {
    drive(out.pin, false);
    out.deadlineUs = 0;
  }
  portEXIT_CRITICAL(&outputLock);
}

bool writeOutput(uint8_t index, bool on, uint32_t durationMs = 0) {
  Output& out = outputs[index];
  if (out.alarm) esp_timer_stop(out.alarm);
  const int64_t delayUs = int64_t(durationMs) * 1000;
  const int64_t deadline = on && delayUs ? esp_timer_get_time() + delayUs : 0;
  // Arm before energizing. Failure leaves even a previously active pin off.
  bool ok = !deadline || (out.alarm && esp_timer_start_once(out.alarm, delayUs) == ESP_OK);
  portENTER_CRITICAL(&outputLock);
  if (deadline && esp_timer_get_time() >= deadline) ok = false;
  out.deadlineUs = ok ? deadline : 0;
  drive(out.pin, on && ok);
  portEXIT_CRITICAL(&outputLock);
  return ok;
}
}

// Global instance
RelayController Relays;

void RelayController::begin() {
  DEBUG_PRINTLN(F("Initializing relays..."));
  
  for (uint8_t i = 0; i < NUM_RELAYS; i++) {
    _relays[i].id = i + 1;  // 1-based IDs for API compatibility
    _relays[i].pin = RELAY_PINS[i];
    _relays[i].lastRunStart = 0;
    _relays[i].lastRunEnd = 0;
    _relays[i].source = RelaySource::NONE;
    _relays[i].isOn = false;
    _relays[i].customName[0] = '\0';

    // Latch the "off" level before enabling the output driver. pinMode first
    // would drive the pin LOW for a moment, which briefly energises an
    // active-LOW relay (and opens its valve) on every boot.
    Output& out = outputs[i];
    out.pin = _relays[i].pin;
    writeOutput(i, false);
    pinMode(_relays[i].pin, OUTPUT);
    if (!out.alarm) {
      esp_timer_create_args_t args = {};
      args.callback = cutoff;
      args.arg = &out;
      args.name = "relay_off";
      if (esp_timer_create(&args, &out.alarm) != ESP_OK) out.alarm = nullptr;
    }

    DEBUG_RELAY("Relay %d initialized on pin %d\n", _relays[i].id, _relays[i].pin);
  }

  loadNames();
}

bool RelayController::setState(uint8_t index, bool on, RelaySource source, uint32_t durationMs) {
  if (!isValidIndex(index)) {
    DEBUG_RELAY("Invalid relay index: %d\n", index);
    return false;
  }
  
  Relay& relay = _relays[index];
  
  // Refresh the hardware deadline even when the logical owner stays the same.
  if (!writeOutput(index, on, durationMs)) {
    on = false;
    source = RelaySource::NONE;
  }
  if (relay.isOn == on && relay.source == source) {
    return false;  // No change needed
  }
  
  // Update state
  relay.isOn = on;
  relay.source = on ? source : RelaySource::NONE;
  
  // Update timestamps
  time_t now = time(nullptr);
  if (on) {
    relay.lastRunStart = now;
  } else {
    relay.lastRunEnd = now;
  }
  
  DEBUG_RELAY("Relay %d: %s (source: %d)\n", 
              relay.id, 
              on ? "ON" : "OFF", 
              static_cast<int>(relay.source));

  notifyChanged(index);
  return true;
}

bool RelayController::getState(uint8_t index) const {
  if (!isValidIndex(index)) return false;
  return _relays[index].isOn;
}

Relay* RelayController::getRelay(uint8_t index) {
  if (!isValidIndex(index)) return nullptr;
  return &_relays[index];
}

const Relay* RelayController::getRelay(uint8_t index) const {
  if (!isValidIndex(index)) return nullptr;
  return &_relays[index];
}

int8_t RelayController::findByRelayId(uint8_t relayId) const {
  for (uint8_t i = 0; i < NUM_RELAYS; i++) {
    if (_relays[i].id == relayId) {
      return static_cast<int8_t>(i);
    }
  }
  return -1;
}

void RelayController::allOff() {
  DEBUG_RELAY("Turning all relays OFF\n");
  
  for (uint8_t i = 0; i < NUM_RELAYS; i++) {
    setState(i, false, RelaySource::NONE);
  }
}

uint8_t RelayController::getActiveCount() const {
  uint8_t count = 0;
  for (uint8_t i = 0; i < NUM_RELAYS; i++) {
    if (_relays[i].isOn) count++;
  }
  return count;
}

bool RelayController::setCustomName(uint8_t index, const char* name) {
  if (!isValidIndex(index)) return false;

  char* current = _relays[index].customName;
  char previous[sizeof(_relays[index].customName)];
  if (!name) name = "";
  if (strlen(name) >= sizeof(previous)) return false;
  if (strcmp(current, name) == 0) return true;
  strcpy(previous, current);
  strcpy(current, name);
  if (saveNames()) return true;
  strcpy(current, previous);
  return false;
}

void RelayController::loadNames() {
  File file = LittleFS.open(RELAY_NAMES_FILE, "r");
  if (!file) return;

  JsonDocument doc;
  if (deserializeJson(doc, file) != DeserializationError::Ok) {
    file.close();
    return;
  }
  file.close();

  for (uint8_t i = 0; i < NUM_RELAYS; i++) {
    char key[4];
    snprintf(key, sizeof(key), "%d", _relays[i].id);
    if (doc[key].is<const char*>()) {
      strlcpy(_relays[i].customName, doc[key].as<const char*>(), sizeof(_relays[i].customName));
      DEBUG_RELAY("Relay %d name: %s\n", _relays[i].id, _relays[i].customName);
    }
  }
}

bool RelayController::saveNames() {
  JsonDocument doc;
  doc.to<JsonObject>();
  for (uint8_t i = 0; i < NUM_RELAYS; i++) {
    if (_relays[i].customName[0] != '\0') {
      char key[4];
      snprintf(key, sizeof(key), "%d", _relays[i].id);
      doc[key] = _relays[i].customName;
    }
  }

  return !doc.overflowed() && writeJsonAtomic(RELAY_NAMES_FILE, doc.as<JsonVariantConst>());
}
