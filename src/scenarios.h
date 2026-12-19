/**
 * DripDrop - Scenario Manager
 *
 * If-this-then-that automation rules evaluated on a 5-second interval.
 * Scenarios are persisted to LittleFS as a single JSON file and parsed once
 * (on load/add/update) into typed structs, so the periodic check never touches
 * the JSON configuration.
 */

#ifndef DRIPDROP_SCENARIOS_H
#define DRIPDROP_SCENARIOS_H

#include <Arduino.h>
#include <ArduinoJson.h>
#include <functional>
#include <vector>
#include <memory>
#include "config.h"
#include "types.h"
#include "scenario_keys.h"

// LittleFS file path for scenario storage
constexpr const char *SCENARIOS_FILE = "/scenarios.json";

// Debounce save delay (ms) — batch rapid API changes into one write
constexpr unsigned long SCENARIO_SAVE_DEBOUNCE_MS = 2000;

enum class ConditionType : uint8_t
{
  TIME,         // fires at hour:minute
  TIME_RANGE,   // true inside [start, end), wrapping past midnight if start > end
  DAY_OF_WEEK,  // true on the selected weekdays
  SENSOR_VALUE  // compares a sensor reading against a threshold
};

enum class CompareOp : uint8_t
{
  GT,
  LT,
  EQ
};

struct Condition
{
  ConditionType type;
  uint16_t startMin = 0;      // TIME / TIME_RANGE: minutes since midnight
  uint16_t endMin = 0;        // TIME_RANGE: minutes since midnight (exclusive)
  uint8_t days = 0;           // DAY_OF_WEEK: bit n set = tm_wday n (0 = Sunday)
  CompareOp op = CompareOp::GT;
  float value = 0.0f;         // SENSOR_VALUE threshold
  String sensorId;            // SENSOR_VALUE module UID
};

enum class ActionType : uint8_t
{
  RELAY,
  DRIVER,
  CALL_URL,
  DISPLAY_TEXT  // not DISPLAY: the ESP32 core #defines it
};

struct UrlAction {
  String url, headers, body;
  bool post = false;
};

struct DisplayAction {
  String rows[4];
  uint32_t timeout = 0;
};

// Only text actions allocate a payload. Relay actions have no strings.
struct Action
{
  ActionType type;
  uint8_t relayId = 0;        // RELAY
  bool on = false;            // RELAY
  uint32_t duration = 0;      // RELAY on: auto-off seconds (as configured)
  uint8_t cmd = 0;            // DRIVER
  std::unique_ptr<String> uid;
  std::unique_ptr<UrlAction> request;
  std::unique_ptr<DisplayAction> display;
};

#ifdef ESP32
static_assert(sizeof(Action) <= 24, "Check scenario action RAM budget");
#endif

struct Scenario
{
  Scenario() = default;
  Scenario(Scenario&&) = default;
  Scenario& operator=(Scenario&&) = default;
  Scenario(const Scenario&) = delete;
  Scenario& operator=(const Scenario&) = delete;

  uint16_t id = 0;
  String name;
  bool isActive = false;
  uint32_t repeatInterval = 0;  // seconds; 0 = fire once per rising edge
  std::vector<Condition> conditions;
  std::vector<Action> actions;

  // Runtime state (not persisted)
  bool fired = false;           // edge detection: already fired this window
  time_t lastRun = 0;           // Unix time of the last fire, 0 = never
  uint16_t jsonSize = 0;        // serialized size, for SCENARIOS_MAX_JSON_BYTES
};

class ScenarioManager
{
public:
  /**
   * Load scenarios from LittleFS - call once in setup()
   */
  void begin();

  /**
   * Evaluate all scenarios against current conditions.
   * Call periodically from loop().
   * @param currentTime Current Unix timestamp
   */
  void check(time_t currentTime);

  /**
   * Add a new scenario from JSON input (without id/lastRun).
   * @param input ScenarioInput JSON object
   * @param outId Receives the assigned ID string
   * @return Error message, or nullptr on success
   */
  const char *add(JsonObjectConst input, String &outId);

  /**
   * Update an existing scenario by ID. Resets its runtime state.
   * @param id Scenario ID string
   * @param input ScenarioInput JSON object
   * @return Error message, or nullptr on success
   */
  const char *update(const char *id, JsonObjectConst input);

  /**
   * Delete a scenario by ID.
   * @return true if found and deleted
   */
  bool remove(const char *id);

  /**
   * Call emit() once per scenario, in order, with that scenario's JSON object
   * (including lastRun). Lets callers stream the list without building it all.
   */
  bool serializeEach(const std::function<void(const String &)> &emit) const;

  /**
   * Serialize all scenarios as one JSON array (including lastRun).
   */
  void serialize(String &output) const;

  /**
   * Get count of stored scenarios.
   */
  uint8_t count() const { return _scenarios.size(); }

  bool saveFailed() const { return _saveFailed; }
  bool flush();  // persist pending changes before export or restart
  bool validImport(JsonArrayConst entries) const;
  void maybeSave(unsigned long now);  // debounce writes in loop()

  /**
   * Immediately execute a scenario's actions, bypassing condition evaluation.
   * Sets fired=true to prevent auto-firing if conditions happen to be true.
   * @param id Scenario ID string
   * @param now Current Unix timestamp
   * @return true if found and executed, false if not found
   */
  bool run(const char *id, time_t now);

private:
  std::vector<Scenario> _scenarios;
  bool _dirty = false;
  bool _saveFailed = false;
  unsigned long _dirtyTime = 0;

  // Cache of sensor reads within a single check() cycle, keyed by I²C address.
  // Several scenarios/conditions can reference the same sensor; this keeps each
  // physical I²C transaction to once per cycle (failures are cached too).
  struct SensorCacheEntry
  {
    uint8_t addr;
    bool ok;
    float value;
  };

  void load();
  void save();
  void markDirty();

  /**
   * Validate a ScenarioInput JSON object and convert it into `out`
   * (everything except id, jsonSize and runtime state).
   * @return Error message, or nullptr if valid
   */
  const char *parse(JsonObjectConst input, Scenario &out) const;

  /**
   * Set s.jsonSize to the scenario's size as stored (id must be set).
   */
  bool measure(Scenario &s) const;

  /**
   * Write a scenario's persisted fields (plus lastRun if withRuntime) to out.
   */
  void toJson(const Scenario &s, JsonObject out, bool withRuntime) const;

  /**
   * Serialized size of all scenarios as stored, with `replaced` (an index, or
   * -1) counted as `replacementSize` bytes instead.
   */
  size_t totalJsonSize(int replaced, size_t replacementSize) const;

  uint16_t nextId() const;

  /**
   * Find a scenario's index by its ID string.
   * @return Index, or -1 if not found or id is not a valid number
   */
  int findIndex(const char *id) const;
  int indexOfId(uint16_t id) const;

  /**
   * Evaluate all conditions for a scenario.
   * @param cache       Per-cycle sensor read cache (deduplicates I²C reads)
   * @param cacheCount  Number of populated cache entries (updated in place)
   * @return true if all conditions pass
   */
  bool evaluateConditions(const std::vector<Condition> &conditions, const struct tm *timeInfo,
                          SensorCacheEntry *cache, uint8_t &cacheCount) const;

  /**
   * Read a sensor by I²C address, returning a cached value if already read
   * this cycle. Caches both successful reads and failures.
   * @return true on a good reading (value populated); false on error.
   */
  bool readSensorCached(uint8_t addr, float &value,
                        SensorCacheEntry *cache, uint8_t &cacheCount) const;

  /**
   * Execute all actions for a scenario.
   */
  void executeActions(const Scenario &scenario);

  /**
   * Record a fire (manual or automatic) and publish the MQTT event.
   */
  void recordFire(Scenario &s, time_t now);
};

extern ScenarioManager Scenarios;

#endif // DRIPDROP_SCENARIOS_H
